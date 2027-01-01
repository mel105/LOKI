#include <loki/geodesy/crustLoadLoader.hpp>

#include "textTable.hpp"

#include <loki/core/exceptions.hpp>
#include <loki/core/logger.hpp>
#include <loki/geodesy/geodesicPolygon.hpp>

#include <algorithm>
#include <cmath>
#include <optional>
#include <unordered_map>

using namespace loki;

namespace loki::geodesy {

namespace {

constexpr double MAX_LATITUDE  = 90.0;
constexpr double MAX_LONGITUDE = 360.0;

/// Height and density of one area as they are in the file.
struct Values {
    std::optional<double> height, density;
};

Eigen::Vector2d position(const Cells& cells, bool geodetic)
{
    const double a = cells.number(1, "the first coordinate");
    const double b = cells.number(2, "the second coordinate");
    if (!geodetic) return {a, b};
    if (!(std::abs(a) <= MAX_LATITUDE) || !(std::abs(b) <= MAX_LONGITUDE)) {
        throw ParseException(cells.where + ": latitude and longitude in degrees are expected.");
    }
    return {b, a};
}

/// Value that may be repeated in the lines of one area, but must not change.
void read(std::optional<double>& value, const Cells& cells, std::size_t column, const std::string& what)
{
    if (!cells.has(column)) return;
    const double v = cells.number(column, what);
    if (value && *value != v) {
        throw DataException(cells.where + ": " + what + " of '" + cells.text[0] + "' has changed. "
                            "An area has one height and one density.");
    }
    value = v;
}

/// Sides that cross each other mean a wrong order of the vertices.
void checkSides(const LoadPolygon& load)
{
    double extent = 0.0;
    for (const Eigen::Vector2d& v : load.vertices) {
        extent = std::max(extent, (v - load.vertices[0]).cwiseAbs().maxCoeff());
    }
    std::vector<GeodPoint> scaled;      // crossedSides() works with degrees
    for (const Eigen::Vector2d& v : load.vertices) {
        const Eigen::Vector2d s = (v - load.vertices[0]) / extent;
        scaled.push_back({s.y(), s.x(), 0.0});
    }
    const std::vector<SidePair> crossed = crossedSides(scaled);
    if (!crossed.empty()) {
        throw DataException("The sides " + std::to_string(crossed[0].first + 1) + " and "
                            + std::to_string(crossed[0].second + 1) + " of the load '" + load.name
                            + "' cross each other. The vertices must go around the area.");
    }
}

} // namespace

CrustLoadData loadCrustLoads(const DeformationAppConfig& cfg)
{
    const CrustLoadConfig&      c         = cfg.deformation.load;
    const char                  delimiter = c.delimiter[0];
    const std::filesystem::path input     = cfg.workspace / "INPUT";
    CrustLoadData               out;
    out.geodetic = c.coordinates == "geodetic";
    out.dataset  = std::filesystem::path(c.file).stem().string();

    constexpr std::size_t                        LOAD_COLUMNS = 5, POINT_COLUMNS = 3;
    std::vector<Values>                          values;
    std::unordered_map<std::string, std::size_t> rows;
    readLines(input / c.file, delimiter, LOAD_COLUMNS, [&](const Cells& cells) {
        if (!cells.has(0)) throw ParseException(cells.where + ": the name of the load is missing.");
        const auto [it, isNew] = rows.emplace(cells.text[0], out.loads.size());
        if (isNew) {
            out.loads.push_back({cells.text[0], {}, 0.0});
            values.emplace_back();
        } else if (it->second + 1 != out.loads.size()) {
            throw DataException(cells.where + ": the vertices of '" + cells.text[0]
                                + "' must be in one block.");
        }
        out.loads[it->second].vertices.push_back(position(cells, out.geodetic));
        read(values[it->second].height, cells, 3, "the height");
        read(values[it->second].density, cells, 4, "the density");
    });
    if (out.loads.empty()) throw DataException("No loads in '" + (input / c.file).string() + "'");
    for (std::size_t i = 0; i < out.loads.size(); ++i) {
        LoadPolygon& load = out.loads[i];
        if (load.vertices.size() > 1 && load.vertices.front() == load.vertices.back()) {
            load.vertices.pop_back();
        }
        if (load.vertices.size() < 3) {
            throw DataException("The load '" + load.name + "' needs at least 3 vertices.");
        }
        if (!values[i].height) throw DataException("The load '" + load.name + "' has no height.");
        const double density = values[i].density.value_or(c.density);
        if (!(density > 0.0)) throw DataException("The density of '" + load.name + "' must be positive.");
        load.surfaceMass = *values[i].height * density;
        checkSides(load);
    }

    if (!c.pointsFile.empty()) {
        std::unordered_map<std::string, std::size_t> names;
        readLines(input / c.pointsFile, delimiter, POINT_COLUMNS, [&](const Cells& cells) {
            if (!cells.has(0)) throw ParseException(cells.where + ": the name of the point is missing.");
            if (!names.emplace(cells.text[0], out.ids.size()).second) {
                throw DataException(cells.where + ": point '" + cells.text[0] + "' is twice in the file.");
            }
            out.ids.push_back(cells.text[0]);
            out.points.push_back(position(cells, out.geodetic));
        });
        if (out.ids.empty()) throw DataException("No points in '" + (input / c.pointsFile).string() + "'");
    }
    if (!c.crustFile.empty()) out.earth = loadCrust(input / c.crustFile, delimiter);
    LOKI_INFO("CrustLoadLoader: " + std::to_string(out.loads.size()) + " loads, "
              + std::to_string(out.ids.size()) + " points");
    return out;
}

} // namespace loki::geodesy
