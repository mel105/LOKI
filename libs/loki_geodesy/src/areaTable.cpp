#include "areaTable.hpp"

#include <loki/core/exceptions.hpp>
#include <loki/geodesy/geodesicPolygon.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <unordered_map>

using namespace loki;

namespace loki::geodesy {

namespace {

constexpr double MAX_LATITUDE  = 90.0;
constexpr double MAX_LONGITUDE = 360.0;
constexpr double TURN          = 360.0;
constexpr double TO_RAD        = std::numbers::pi / 180.0;
constexpr double MIN_COSINE    = 0.01;      // of the latitude, keeps the map near a pole usable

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

/// Sides that cross each other mean a wrong order of the vertices.
void checkSides(const NamedArea& area)
{
    double extent = 0.0;
    for (const Eigen::Vector2d& v : area.vertices) {
        extent = std::max(extent, (v - area.vertices[0]).cwiseAbs().maxCoeff());
    }
    std::vector<GeodPoint> scaled;      // crossedSides() works with degrees
    for (const Eigen::Vector2d& v : area.vertices) {
        const Eigen::Vector2d s = (v - area.vertices[0]) / extent;
        scaled.push_back({s.y(), s.x(), 0.0});
    }
    const std::vector<SidePair> crossed = crossedSides(scaled);
    if (!crossed.empty()) {
        throw DataException("The sides " + std::to_string(crossed[0].first + 1) + " and "
                            + std::to_string(crossed[0].second + 1) + " of '" + area.name
                            + "' cross each other. The vertices must go around the area.");
    }
}

} // namespace

std::vector<NamedArea> readAreas(const std::filesystem::path& path, char delimiter,
                                 const std::vector<std::string>& columns, bool geodetic)
{
    constexpr std::size_t                        FIRST = 3;
    std::vector<NamedArea>                       areas;
    std::unordered_map<std::string, std::size_t> rows;
    readLines(path, delimiter, FIRST + columns.size(), [&](const Cells& cells) {
        if (!cells.has(0)) throw ParseException(cells.where + ": the name of the area is missing.");
        const std::string& name       = cells.text[0];
        const auto [it, isNew] = rows.emplace(name, areas.size());
        if (isNew) {
            areas.push_back({name, {}, {std::vector<std::string>(columns.size()), cells.where}});
        } else if (it->second + 1 != areas.size()) {
            throw DataException(cells.where + ": the vertices of '" + name + "' must be in one block.");
        }
        NamedArea& area = areas[it->second];
        area.vertices.push_back(position(cells, geodetic));
        for (std::size_t i = 0; i < columns.size(); ++i) {
            if (!cells.has(FIRST + i)) continue;
            const std::string& text = cells.text[FIRST + i];
            if (area.values.has(i) && area.values.text[i] != text) {
                throw DataException(cells.where + ": " + columns[i] + " of '" + name + "' has changed. "
                                    "An area has only one.");
            }
            area.values.text[i] = text;
        }
    });
    if (areas.empty()) throw DataException("No areas in '" + path.string() + "'");
    for (NamedArea& area : areas) {
        if (area.vertices.size() > 1 && area.vertices.front() == area.vertices.back()) {
            area.vertices.pop_back();
        }
        if (area.vertices.size() < 3) {
            throw DataException("The area '" + area.name + "' needs at least 3 vertices.");
        }
        checkSides(area);
    }
    return areas;
}

NamedPoints readPoints(const std::filesystem::path& path, char delimiter, bool geodetic)
{
    constexpr std::size_t                        COLUMNS = 3;
    NamedPoints                                  out;
    std::unordered_map<std::string, std::size_t> names;
    readLines(path, delimiter, COLUMNS, [&](const Cells& cells) {
        if (!cells.has(0)) throw ParseException(cells.where + ": the name of the point is missing.");
        if (!names.emplace(cells.text[0], out.ids.size()).second) {
            throw DataException(cells.where + ": point '" + cells.text[0] + "' is twice in the file.");
        }
        out.ids.push_back(cells.text[0]);
        out.points.push_back(position(cells, geodetic));
    });
    if (out.ids.empty()) throw DataException("No points in '" + path.string() + "'");
    return out;
}

std::vector<Eigen::Vector2d> mapNodes(const std::vector<std::vector<Eigen::Vector2d>>& areas,
                                      bool geodetic, int count, double margin)
{
    Eigen::Vector2d lower = Eigen::Vector2d::Constant(std::numeric_limits<double>::max());
    Eigen::Vector2d upper = -lower;
    const double    first = areas.at(0).at(0).x();
    for (const std::vector<Eigen::Vector2d>& area : areas) {
        for (Eigen::Vector2d v : area) {
            // Longitudes continue across the date line.
            if (geodetic) v.x() -= TURN * std::round((v.x() - first) / TURN);
            lower = lower.cwiseMin(v);
            upper = upper.cwiseMax(v);
        }
    }
    // Axis x in units of y, so that the nodes are in squares.
    const Eigen::Vector2d middle  = 0.5 * (lower + upper);
    const double          stretch = geodetic ? std::max(MIN_COSINE, std::cos(middle.y() * TO_RAD)) : 1.0;
    Eigen::Vector2d       half    = 0.5 * (upper - lower);
    half.x() *= stretch;
    half.array() += margin * half.maxCoeff();
    const double step = 2.0 * half.maxCoeff() / (count - 1);
    const int    nx   = std::max(1, static_cast<int>(std::round(half.x() / step)));
    const int    ny   = std::max(1, static_cast<int>(std::round(half.y() / step)));
    std::vector<Eigen::Vector2d> nodes;
    for (int j = -ny; j <= ny; ++j) {
        for (int i = -nx; i <= nx; ++i) {
            const Eigen::Vector2d node(middle.x() + i * step / stretch, middle.y() + j * step);
            if (!geodetic || std::abs(node.y()) <= MAX_LATITUDE) nodes.push_back(node);
        }
    }
    return nodes;
}

} // namespace loki::geodesy
