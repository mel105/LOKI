#include <loki/geodesy/networkLoader.hpp>

#include "textTable.hpp"

#include <loki/core/exceptions.hpp>
#include <loki/core/logger.hpp>

#include <cmath>
#include <cstddef>
#include <numbers>
#include <unordered_map>
#include <utility>

using namespace loki;

namespace loki::geodesy {

namespace {

std::filesystem::path resolve(const AppConfig& cfg, const std::string& file)
{
    const std::filesystem::path p(file);
    return p.is_absolute() ? p : cfg.workspace / "INPUT" / p;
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

constexpr double MM     = 1.0e-3;
constexpr double ARCSEC = std::numbers::pi / (180.0 * 3600.0);

/// Radians in the unit of the angles and in the unit of their accuracy.
struct AngleFactors {
    double value;
    double sigma;
};

AngleFactors angleFactors(const std::string& unit)
{
    const bool   isGon = unit == "gon";
    const double value = std::numbers::pi / (isGon ? 200.0 : 180.0);
    return {value, value / (isGon ? 1000.0 : 3600.0)};
}

/// Type of a measurement by its name in the first cell.
template <typename Type>
Type observationType(const Cells& cells, const std::vector<std::pair<std::string, Type>>& names)
{
    if (!cells.has(0)) throw ParseException(cells.where + ": the type is missing.");
    std::string valid;
    for (const auto& [name, type] : names) {
        if (cells.text[0] == name) return type;
        valid += (valid.empty() ? "" : ", ") + name;
    }
    throw ParseException(cells.where + ": unknown measurement '" + cells.text[0] + "'. Valid: " + valid
                         + ".");
}

NetworkPointRole roleOf(const Cells& cells)
{
    if (!cells.has(0)) throw ParseException(cells.where + ": the name of the point is missing.");
    const std::string role = cells.has(1) ? cells.text[1] : "new";
    if (role == "fixed") return NetworkPointRole::FIXED;
    if (role == "weighted") return NetworkPointRole::WEIGHTED;
    if (role == "new") return NetworkPointRole::NEW;
    throw ParseException(cells.where + ": the second column is '" + role
                         + "'. Valid: fixed, weighted, new.");
}

void allowColumns(const Cells& cells, std::size_t columns)
{
    if (cells.text.size() > columns) {
        throw ParseException(cells.where + ": too many columns for '" + cells.text[0] + "'.");
    }
}

/// Standard deviation in the cell, or the default one.
double sigmaIn(const Cells& cells, std::size_t i, double sigma)
{
    if (cells.has(i)) sigma = cells.number(i, "the accuracy");
    if (!(sigma > 0.0)) throw ParseException(cells.where + ": the accuracy must be positive.");
    return sigma;
}

/// Points of the file; points that only the measurements have are added as new ones.
template <typename Point>
class PointList {
public:
    void add(Point p)
    {
        if (!m_rows.emplace(p.id, m_points.size()).second) {
            throw DataException("Point '" + p.id + "' is twice in the file with the points.");
        }
        m_points.push_back(std::move(p));
        m_measured.push_back(false);
    }

    /// Index of the point in a cell of a measurement.
    std::size_t use(const Cells& cells, std::size_t i)
    {
        if (!cells.has(i)) throw ParseException(cells.where + ": the name of a point is missing.");
        if (!m_rows.contains(cells.text[i])) {
            Point p;
            p.id = cells.text[i];
            add(std::move(p));
        }
        const std::size_t row = m_rows.at(cells.text[i]);
        m_measured[row]       = true;
        return row;
    }

    [[nodiscard]] std::vector<Point>& points() { return m_points; }

    /// Distance of two points from their coordinates, 1 m if one of them has none.
    [[nodiscard]] double distance(std::size_t a, std::size_t b) const
    {
        const auto& p = m_points[a].position;
        const auto& q = m_points[b].position;
        return p && q && *p != *q ? (*q - *p).norm() : 1.0;
    }

    /// Nothing is measured yet, so the coordinates of a plan cannot be computed.
    void requirePositions() const
    {
        for (const Point& p : m_points) {
            if (!p.position) {
                throw DataException("Point '" + p.id + "' has no coordinates. A plan needs approximate "
                                    "coordinates of all points, from a map for example.");
            }
        }
    }

    /// Leaves out the points without measurements and renumbers the measurements.
    template <typename Data>
    void moveTo(Data& out)
    {
        std::vector<std::size_t> place(m_points.size(), 0);
        for (std::size_t i = 0; i < m_points.size(); ++i) {
            place[i] = out.points.size();
            if (m_measured[i]) out.points.push_back(std::move(m_points[i]));
            else out.unused.push_back(m_points[i].id);
        }
        for (auto& o : out.observations) {
            o.station      = place[o.station];
            o.target       = place[o.target];
            o.secondTarget = o.type == decltype(o.type)::ANGLE ? place[o.secondTarget] : 0;
        }
        if (out.observations.empty()) {
            throw DataException("NetworkLoader: no measurements in '" + out.observationsPath.string()
                                + "'");
        }
        LOKI_INFO("NetworkLoader: loaded " + std::to_string(out.points.size()) + " points and "
                  + std::to_string(out.observations.size()) + " measurements");
    }

private:
    std::vector<Point>                           m_points;
    std::vector<bool>                            m_measured;
    std::unordered_map<std::string, std::size_t> m_rows;
};

/// Numbers of the sets of directions by the station and the name of the set.
class SetList {
public:
    explicit SetList(std::vector<std::string>& names) : m_names(names) {}

    std::size_t use(const Cells& cells, std::size_t i)
    {
        const std::string name = cells.text[1] + (cells.has(i) ? ", " + cells.text[i] : "");
        const auto [it, isNew] = m_rows.emplace(name, m_names.size());
        if (isNew) m_names.push_back(name);
        return it->second;
    }

private:
    std::vector<std::string>&                    m_names;
    std::unordered_map<std::string, std::size_t> m_rows;
};

} // namespace

HorizontalData loadHorizontalNetwork(const NetworkAppConfig& cfg)
{
    const NetworkConfig&           c     = cfg.network;
    const HorizontalNetworkConfig& h     = c.horizontal;
    const AngleFactors             angle = angleFactors(h.angleUnit);
    HorizontalData                 out;
    out.observationsPath = resolve(cfg, c.observations.file);

    PointList<PlanPoint> points;
    readLines(resolve(cfg, c.points.file), c.points.delimiter[0], 7, [&](const Cells& cells) {
        PlanPoint p;
        p.role = roleOf(cells);
        p.id   = cells.text[0];
        if (p.role != PlanPointRole::NEW || cells.has(2) || cells.has(3)) {
            p.position = Eigen::Vector2d(cells.number(2, "the first coordinate"),
                                         cells.number(3, "the second coordinate"));
        }
        if (p.role == PlanPointRole::WEIGHTED) {
            p.covariance = planCovariance(cells, 4);
        } else if (cells.text.size() > 4) {
            throw ParseException(cells.where + ": only a weighted point has an accuracy.");
        }
        points.add(std::move(p));
    });

    using Type = PlanObservationType;
    SetList sets(out.sets);
    readLines(out.observationsPath, c.observations.delimiter[0], 8, [&](const Cells& cells) {
        PlanObservation o{};
        o.type = observationType<Type>(cells, {{"distance", Type::DISTANCE}, {"direction", Type::DIRECTION},
                                               {"angle", Type::ANGLE}, {"bearing", Type::BEARING},
                                               {"vector", Type::VECTOR}});
        o.station = points.use(cells, 1);
        o.target  = points.use(cells, 2);
        // The values of a plan are computed later from the coordinates.
        const auto angular = [&](std::size_t first, std::size_t columns) {
            allowColumns(cells, columns);
            o.value.x() = c.isPlan() ? 0.0 : angle.value * cells.number(first, "the measured value");
            o.covariance(0, 0) = std::pow(sigmaIn(cells, first + 1, h.directionSigma) * angle.sigma, 2);
        };
        switch (o.type) {
            case Type::DISTANCE:
                allowColumns(cells, 5);
                o.value.x()        = c.isPlan() ? points.distance(o.station, o.target)
                                                : cells.number(3, "the distance");
                o.covariance(0, 0) = std::pow(
                    MM * sigmaIn(cells, 4, std::hypot(h.distanceSigmaMm,
                                                      h.distanceSigmaPpm * o.value.x() * MM)), 2);
                break;
            case Type::DIRECTION:
                angular(3, 6);
                o.set = sets.use(cells, 5);
                break;
            case Type::ANGLE:
                o.secondTarget = points.use(cells, 3);
                angular(4, 6);
                break;
            case Type::BEARING:
                angular(3, 5);
                break;
            case Type::VECTOR:
                if (!c.isPlan()) {
                    o.value = {cells.number(3, "the first difference"),
                               cells.number(4, "the second difference")};
                }
                o.covariance = planCovariance(cells, 5);
                break;
        }
        out.observations.push_back(o);
    });
    if (c.isPlan()) points.requirePositions();
    points.moveTo(out);
    return out;
}

namespace {

/// Covariance [m^2] from three sigmas [mm] and the correlations 12, 13, 23 (0 if missing).
Eigen::Matrix3d spatialCovariance(const Cells& cells, std::size_t first, bool correlations)
{
    Eigen::Vector3d sigma;
    for (std::size_t i = 0; i < 3; ++i) {
        sigma(static_cast<Eigen::Index>(i)) = MM * sigmaIn(cells, first + i, 0.0);
    }
    Eigen::Matrix3d c = sigma.cwiseAbs2().asDiagonal();
    if (!correlations) return c;
    std::size_t at = first + 3;
    for (const auto& [i, k] : {std::pair{0, 1}, std::pair{0, 2}, std::pair{1, 2}}) {
        const double r = cells.has(at) ? cells.number(at, "the correlation") : 0.0;
        ++at;
        if (!(std::abs(r) < 1.0)) {
            throw ParseException(cells.where + ": a correlation must be between -1 and 1.");
        }
        c(i, k) = c(k, i) = r * sigma(i) * sigma(k);
    }
    return c;
}

} // namespace

SpatialData loadSpatialNetwork(const NetworkAppConfig& cfg)
{
    const NetworkConfig&        c     = cfg.network;
    const SpatialNetworkConfig& s     = c.spatial;
    const AngleFactors          angle = angleFactors(s.angleUnit);

    PointList<SpatialPoint>      points;
    std::vector<Eigen::Vector3d> given;
    readLines(resolve(cfg, c.points.file), c.points.delimiter[0], 11, [&](const Cells& cells) {
        SpatialPoint p;
        p.role = roleOf(cells);
        p.id   = cells.text[0];
        if (p.role != NetworkPointRole::NEW || cells.has(2) || cells.has(3) || cells.has(4)) {
            p.position = Eigen::Vector3d(cells.number(2, "the first coordinate"),
                                         cells.number(3, "the second coordinate"),
                                         cells.number(4, "the third coordinate"));
            given.push_back(*p.position);
        }
        if (p.role == NetworkPointRole::WEIGHTED) {
            p.covariance = spatialCovariance(cells, 5, false);
        } else if (cells.has(5) || cells.has(6) || cells.has(7)) {
            throw ParseException(cells.where + ": only a weighted point has an accuracy.");
        }
        if (cells.has(8)) p.deflection.x() = ARCSEC * cells.number(8, "the deflection xi");
        if (cells.has(9)) p.deflection.y() = ARCSEC * cells.number(9, "the deflection eta");
        if (cells.has(10)) p.geoidHeight = cells.number(10, "the height of the geoid");
        points.add(std::move(p));
    });
    SpatialFrame frame(c, given);
    for (SpatialPoint& p : points.points()) {
        try {
            if (p.position) p.position = frame.toEcef(*p.position);
        } catch (const DataException& ex) {
            throw DataException("Point '" + p.id + "': " + ex.what());
        }
    }

    // The values of a plan are computed later from the coordinates.
    SpatialData out{{}, {}, {}, {}, resolve(cfg, c.observations.file), std::move(frame)};
    SetList     sets(out.sets);
    using Type = SpatialObservationType;
    readLines(out.observationsPath, c.observations.delimiter[0], 12, [&](const Cells& cells) {
        SpatialObservation o{};
        o.type = observationType<Type>(cells, {{"distance", Type::DISTANCE}, {"zenith", Type::ZENITH},
                                               {"direction", Type::DIRECTION}, {"angle", Type::ANGLE},
                                               {"azimuth", Type::AZIMUTH}, {"height", Type::HEIGHT},
                                               {"vector", Type::VECTOR}});
        o.station = points.use(cells, 1);
        o.target  = points.use(cells, 2);
        // The value, its accuracy and the allowed number of columns.
        const auto single = [&](std::size_t first, double unit, double sigma, double sigmaUnit,
                                std::size_t columns) {
            allowColumns(cells, columns);
            if (!c.isPlan()) o.value.x() = unit * cells.number(first, "the measured value");
            o.covariance(0, 0) = std::pow(sigmaIn(cells, first + 1, sigma) * sigmaUnit, 2);
        };
        const auto sightHeights = [&] {
            if (cells.has(5)) o.instrumentHeight = cells.number(5, "the height of the instrument");
            if (cells.has(6)) o.targetHeight = cells.number(6, "the height of the target");
        };
        switch (o.type) {
            case Type::DISTANCE: {
                if (c.isPlan()) o.value.x() = points.distance(o.station, o.target);
                const double km = MM * (c.isPlan() ? o.value.x() : cells.number(3, "the distance"));
                single(3, 1.0, std::hypot(s.distanceSigmaMm, s.distanceSigmaPpm * km), MM, 7);
                sightHeights();
                break;
            }
            case Type::ZENITH:
                if (c.isPlan()) o.value.x() = std::numbers::pi / 2.0;
                single(3, angle.value, s.zenithSigma, angle.sigma, 7);
                sightHeights();
                break;
            case Type::DIRECTION:
                single(3, angle.value, s.directionSigma, angle.sigma, 6);
                o.set = sets.use(cells, 5);
                break;
            case Type::ANGLE:
                o.secondTarget = points.use(cells, 3);
                single(4, angle.value, s.directionSigma, angle.sigma, 6);
                break;
            case Type::AZIMUTH:
                single(3, angle.value, s.directionSigma, angle.sigma, 5);
                break;
            case Type::HEIGHT:
                single(3, 1.0, s.heightSigmaMm, MM, 5);
                break;
            case Type::VECTOR:
                if (!c.isPlan()) {
                    o.value = {cells.number(3, "the first difference"),
                               cells.number(4, "the second difference"),
                               cells.number(5, "the third difference")};
                }
                o.covariance = spatialCovariance(cells, 6, true);
                o.axes       = out.frame.vectorAxes();
                break;
        }
        out.observations.push_back(o);
    });
    if (c.isPlan()) points.requirePositions();
    points.moveTo(out);
    return out;
}

} // namespace loki::geodesy
