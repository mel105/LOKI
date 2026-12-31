#include <loki/geodesy/networkLoader.hpp>

#include <loki/core/exceptions.hpp>
#include <loki/core/logger.hpp>

#include <cmath>
#include <cstddef>
#include <fstream>
#include <functional>
#include <numbers>
#include <unordered_map>
#include <utility>

using namespace loki;

namespace loki::geodesy {

namespace {

/// Cells of one line without spaces and quotes around them.
struct Cells {
    std::vector<std::string> text;
    std::string              where;     // file and line for the messages

    [[nodiscard]] bool has(std::size_t i) const { return i < text.size() && !text[i].empty(); }

    [[nodiscard]] double number(std::size_t i, const std::string& what) const
    {
        if (!has(i)) throw ParseException(where + ": " + what + " is missing.");
        std::size_t used  = 0;
        double      value = 0.0;
        try {
            value = std::stod(text[i], &used);
        } catch (const std::exception&) {
            used = 0;
        }
        if (used != text[i].size() || !std::isfinite(value)) {
            throw ParseException(where + ": " + what + " '" + text[i] + "' is not a number.");
        }
        return value;
    }
};

std::filesystem::path resolve(const AppConfig& cfg, const std::string& file)
{
    const std::filesystem::path p(file);
    return p.is_absolute() ? p : cfg.workspace / "INPUT" / p;
}

void readLines(const std::filesystem::path& path, char delimiter, std::size_t maxCells,
               const std::function<void(const Cells&)>& handle)
{
    std::ifstream file(path);
    if (!file.is_open()) {
        throw FileNotFoundException("NetworkLoader: cannot open '" + path.string() + "'");
    }
    constexpr const char* BLANK = " \t\r\"";
    std::string           line;
    for (int number = 1; std::getline(file, line); ++number) {
        const std::size_t begin = line.find_first_not_of(BLANK);
        if (begin == std::string::npos || line[begin] == '#') continue;
        Cells cells;
        cells.where = path.filename().string() + ", line " + std::to_string(number);
        for (std::size_t from = 0; from != std::string::npos;) {
            const std::size_t end  = line.find(delimiter, from);
            const std::string cell = line.substr(from, end - from);
            const std::size_t a    = cell.find_first_not_of(BLANK);
            const std::size_t b    = cell.find_last_not_of(BLANK);
            cells.text.push_back(a == std::string::npos ? "" : cell.substr(a, b - a + 1));
            from = end == std::string::npos ? end : end + 1;
        }
        while (!cells.text.empty() && cells.text.back().empty()) cells.text.pop_back();
        if (cells.text.size() > maxCells) {
            throw ParseException(cells.where + ": at most " + std::to_string(maxCells)
                                 + " columns are expected, it has "
                                 + std::to_string(cells.text.size()) + ".");
        }
        if (cells.text.empty()) continue;
        handle(cells);
    }
}

} // namespace

NetworkData loadNetwork(const NetworkAppConfig& cfg)
{
    const NetworkConfig&        c = cfg.network;
    NetworkData                 out;
    const std::filesystem::path pointsPath = resolve(cfg, c.points.file);
    out.observationsPath                   = resolve(cfg, c.observations.file);

    readLines(pointsPath, c.points.delimiter[0], 5, [&](const Cells& cells) {
        NetworkPointRow p;
        if (!cells.has(0)) throw ParseException(cells.where + ": the name of the point is missing.");
        p.id = cells.text[0];
        if (cells.has(1)) p.height = cells.number(1, "the height");
        if (cells.has(2)) p.sigmaMm = cells.number(2, "the accuracy of the height");
        if (p.sigmaMm < 0.0 || (cells.has(2) && !p.height)) {
            throw ParseException(cells.where + ": the accuracy must not be negative and needs a "
                                 "height.");
        }
        if (cells.has(3) || cells.has(4)) {
            p.plan = Eigen::Vector2d(cells.number(3, "the first plan coordinate"),
                                     cells.number(4, "the second plan coordinate"));
        }
        out.points.push_back(std::move(p));
    });
    readLines(out.observationsPath, c.observations.delimiter[0], 4, [&](const Cells& cells) {
        if (!cells.has(0) || !cells.has(1)) {
            throw ParseException(cells.where + ": the names of both points are needed.");
        }
        NetworkObservationRow o{cells.text[0], cells.text[1],
                                cells.number(2, "the height difference"),
                                cells.number(3, "the length, number of setups or accuracy")};
        if (!(o.weight > 0.0)) {
            throw ParseException(cells.where + ": the fourth column must be positive.");
        }
        out.observations.push_back(std::move(o));
    });
    if (out.observations.empty()) {
        throw DataException("NetworkLoader: no measurements in '" + out.observationsPath.string()
                            + "'");
    }
    LOKI_INFO("NetworkLoader: loaded " + std::to_string(out.points.size()) + " points and "
              + std::to_string(out.observations.size()) + " height differences");
    return out;
}

namespace {

constexpr double MM = 1.0e-3;

/// Covariance [m^2] from the cells sigma, sigma [mm], correlation (0 if it is missing).
Eigen::Matrix2d planCovariance(const Cells& cells, std::size_t first)
{
    const double a   = MM * cells.number(first, "the first accuracy");
    const double b   = MM * cells.number(first + 1, "the second accuracy");
    const double rho = cells.has(first + 2) ? cells.number(first + 2, "the correlation") : 0.0;
    if (!(a > 0.0 && b > 0.0 && std::abs(rho) < 1.0)) {
        throw ParseException(cells.where + ": the accuracy must be positive and the correlation "
                             "between -1 and 1.");
    }
    Eigen::Matrix2d c;
    c << a * a, rho * a * b, rho * a * b, b * b;
    return c;
}

PlanObservationType observationType(const Cells& cells)
{
    const std::string& name = cells.text[0];
    if (name == "distance") return PlanObservationType::DISTANCE;
    if (name == "direction") return PlanObservationType::DIRECTION;
    if (name == "angle") return PlanObservationType::ANGLE;
    if (name == "bearing") return PlanObservationType::BEARING;
    if (name == "vector") return PlanObservationType::VECTOR;
    throw ParseException(cells.where + ": unknown measurement '" + name + "'. Valid: distance, "
                         "direction, angle, bearing, vector.");
}

} // namespace

HorizontalData loadHorizontalNetwork(const NetworkAppConfig& cfg)
{
    const NetworkConfig&           c      = cfg.network;
    const HorizontalNetworkConfig& h      = c.horizontal;
    const bool                     isGon  = h.angleUnit == "gon";
    const double                   angle  = std::numbers::pi / (isGon ? 200.0 : 180.0);
    const double                   sigmaA = angle / (isGon ? 1000.0 : 3600.0);
    HorizontalData                 out;
    out.observationsPath = resolve(cfg, c.observations.file);

    // Names of the points first; the indices follow from the file with the points.
    std::vector<PlanPoint>                       listed;
    std::unordered_map<std::string, std::size_t> rows;
    readLines(resolve(cfg, c.points.file), c.points.delimiter[0], 7, [&](const Cells& cells) {
        PlanPoint p;
        if (!cells.has(0)) throw ParseException(cells.where + ": the name of the point is missing.");
        p.id                   = cells.text[0];
        const std::string role = cells.has(1) ? cells.text[1] : "new";
        if (role == "fixed") p.role = PlanPointRole::FIXED;
        else if (role == "weighted") p.role = PlanPointRole::WEIGHTED;
        else if (role != "new") {
            throw ParseException(cells.where + ": the second column is '" + role
                                 + "'. Valid: fixed, weighted, new.");
        }
        if (p.role != PlanPointRole::NEW || cells.has(2) || cells.has(3)) {
            p.position = Eigen::Vector2d(cells.number(2, "the first coordinate"),
                                         cells.number(3, "the second coordinate"));
        }
        if (p.role == PlanPointRole::WEIGHTED) {
            p.covariance = planCovariance(cells, 4);
        } else if (cells.text.size() > 4) {
            throw ParseException(cells.where + ": only a weighted point has an accuracy.");
        }
        if (!rows.emplace(p.id, listed.size()).second) {
            throw DataException("Point '" + p.id + "' is twice in the file with the points.");
        }
        listed.push_back(std::move(p));
    });

    std::vector<bool>                            measured(listed.size(), false);
    std::unordered_map<std::string, std::size_t> sets;
    readLines(out.observationsPath, c.observations.delimiter[0], 8, [&](const Cells& cells) {
        PlanObservation o{};
        if (!cells.has(0)) throw ParseException(cells.where + ": the type is missing.");
        o.type = observationType(cells);
        const auto point = [&](std::size_t i) {
            if (!cells.has(i)) throw ParseException(cells.where + ": the name of a point is missing.");
            const auto [it, isNew] = rows.emplace(cells.text[i], listed.size());
            if (isNew) {
                listed.push_back({cells.text[i], PlanPointRole::NEW, std::nullopt,
                                  Eigen::Matrix2d::Zero()});
                measured.push_back(false);
            }
            measured[it->second] = true;
            return it->second;
        };
        const auto single = [&](std::size_t first, double unit, double sigmaUnit, double sigma,
                                std::size_t columns) {
            if (cells.text.size() > columns) {
                throw ParseException(cells.where + ": too many columns for '" + cells.text[0] + "'.");
            }
            o.value.x() = unit * cells.number(first, "the measured value");
            if (cells.has(first + 1)) sigma = cells.number(first + 1, "the accuracy");
            if (!(sigma > 0.0)) throw ParseException(cells.where + ": the accuracy must be positive.");
            o.covariance(0, 0) = std::pow(sigma * sigmaUnit, 2);
        };
        o.station = point(1);
        o.target  = point(2);
        switch (o.type) {
            case PlanObservationType::DISTANCE: {
                const double km = cells.number(3, "the distance") / 1000.0;
                single(3, 1.0, MM, std::hypot(h.distanceSigmaMm, h.distanceSigmaPpm * km), 5);
                break;
            }
            case PlanObservationType::DIRECTION: {
                single(3, angle, sigmaA, h.directionSigma, 6);
                const std::string name = cells.text[1] + (cells.has(5) ? ", " + cells.text[5] : "");
                const auto [it, isNew] = sets.emplace(name, out.sets.size());
                if (isNew) out.sets.push_back(name);
                o.set = it->second;
                break;
            }
            case PlanObservationType::ANGLE:
                o.secondTarget = point(3);
                single(4, angle, sigmaA, h.directionSigma, 6);
                break;
            case PlanObservationType::BEARING:
                single(3, angle, sigmaA, h.directionSigma, 5);
                break;
            case PlanObservationType::VECTOR:
                o.value      = {cells.number(3, "the first difference"),
                                cells.number(4, "the second difference")};
                o.covariance = planCovariance(cells, 5);
                break;
        }
        out.observations.push_back(o);
    });
    if (out.observations.empty()) {
        throw DataException("NetworkLoader: no measurements in '" + out.observationsPath.string()
                            + "'");
    }

    std::vector<std::size_t> place(listed.size(), 0);
    for (std::size_t i = 0; i < listed.size(); ++i) {
        place[i] = out.points.size();
        if (measured[i]) out.points.push_back(listed[i]);
        else out.unused.push_back(listed[i].id);
    }
    for (PlanObservation& o : out.observations) {
        o.station      = place[o.station];
        o.target       = place[o.target];
        o.secondTarget = o.type == PlanObservationType::ANGLE ? place[o.secondTarget] : 0;
    }
    LOKI_INFO("NetworkLoader: loaded " + std::to_string(out.points.size()) + " points and "
              + std::to_string(out.observations.size()) + " measurements");
    return out;
}

} // namespace loki::geodesy
