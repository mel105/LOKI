#include <loki/geodesy/spatialAdjustment.hpp>

#include "networkCore.hpp"

#include <loki/core/exceptions.hpp>
#include <loki/geodesy/coordTransform.hpp>
#include <loki/geodesy/horizontalAdjustment.hpp>
#include <loki/math/ellipsoid.hpp>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <utility>

using namespace loki;

namespace loki::geodesy {

namespace {

using Type = SpatialObservationType;

constexpr double RAD2DEG        = 180.0 / std::numbers::pi;
constexpr double EARTH_RADIUS_M = 6371000.0;     // of the definition of the refraction coefficient
constexpr double MIN_DISTANCE_M = 1.0e-3;
constexpr int    GENERATORS     = 6;             // three shifts, three rotations
constexpr int    HEIGHT_STEPS   = 4;             // each one is about 1000 times more accurate

const loki::math::Ellipsoid& ellipsoid()
{
    static const loki::math::Ellipsoid ell = loki::math::makeEllipsoid("GRS80");
    return ell;
}

GeodPoint geodetic(const Eigen::Vector3d& x) { return ecef2geod({x.x(), x.y(), x.z()}, ellipsoid()); }

int dimensionOf(const SpatialObservation& o) { return o.type == Type::VECTOR ? 3 : 1; }

std::string nameOf(const std::vector<SpatialPoint>& points, const SpatialObservation& o, std::size_t i)
{
    return "Measurement " + std::to_string(i + 1) + " (" + points[o.station].id + " - "
           + points[o.target].id + ")";
}

void checkInput(const std::vector<SpatialPoint>& points,
                const std::vector<SpatialObservation>& observations)
{
    for (const SpatialPoint& p : points) {
        if (p.role != NetworkPointRole::NEW && !p.position) {
            throw DataException("Known point '" + p.id + "' has no coordinates.");
        }
        if ((p.position && !p.position->allFinite()) || !p.deflection.allFinite()
            || (p.geoidHeight && !std::isfinite(*p.geoidHeight))) {
            throw DataException("Point '" + p.id + "': wrong coordinates.");
        }
    }
    for (std::size_t i = 0; i < observations.size(); ++i) {
        const SpatialObservation& o       = observations[i];
        const bool                isAngle = o.type == Type::ANGLE;
        if (std::max({o.station, o.target, isAngle ? o.secondTarget : 0}) >= points.size()) {
            throw DataException("Measurement " + std::to_string(i + 1)
                                + " has a point that does not exist.");
        }
        if (o.station == o.target
            || (isAngle && (o.secondTarget == o.station || o.secondTarget == o.target))) {
            throw DataException(nameOf(points, o, i) + " has the same point twice.");
        }
        if (!o.value.allFinite() || !std::isfinite(o.instrumentHeight) || !std::isfinite(o.targetHeight)
            || (o.type == Type::DISTANCE && !(o.value.x() > 0.0))) {
            throw DataException(nameOf(points, o, i) + ": wrong value.");
        }
        if (o.type == Type::ZENITH && !(o.value.x() > 0.0 && o.value.x() < std::numbers::pi)) {
            throw DataException(nameOf(points, o, i) + ": the zenith angle must be between the zenith "
                                "and the nadir (face left); use the mean of both faces.");
        }
    }
}

double geoidHeight(const SpatialPoint& point, const GeodPoint& g, const SpatialSettings& settings)
{
    if (point.geoidHeight) return *point.geoidHeight;
    return settings.geoidHeight ? settings.geoidHeight(g.lat, g.lon) : 0.0;
}

// -----------------------------------------------------------------------------
//  Approximate coordinates
// -----------------------------------------------------------------------------

/// Plan in the horizon of the middle of the known points, then the heights point by point.
class SpatialResolver {
public:
    SpatialResolver(const std::vector<SpatialPoint>& points,
                    const std::vector<SpatialObservation>& observations, const SpatialSettings& settings)
        : m_points(points), m_observations(observations), m_settings(settings)
    {
        double known = 0.0;
        m_origin.setZero();
        for (const SpatialPoint& p : points) {
            m_positions.push_back(p.position);
            if (p.position) { m_origin += *p.position; known += 1.0; }
        }
        if (!(known > 0.0)) throw DataException("No point of the network has coordinates.");
        m_origin         /= known;
        m_geodetic        = geodetic(m_origin);
        m_horizon         = ecefEnuRotMat(m_geodetic.lat, m_geodetic.lon);
    }

    std::vector<Eigen::Vector3d> run()
    {
        const auto missing = [&] {
            return std::find(m_positions.begin(), m_positions.end(), std::nullopt) != m_positions.end();
        };
        if (missing()) {
            plan();
            while (missing() && heights()) {}
        }
        std::vector<Eigen::Vector3d> out;
        for (std::size_t p = 0; p < m_points.size(); ++p) {
            if (!m_positions[p]) {
                throw DataException("Point '" + m_points[p].id + "': the height cannot be computed from "
                                    "the measurements. It needs a zenith angle, a height difference, a "
                                    "vector or coordinates in the file with the points.");
            }
            out.push_back(*m_positions[p]);
        }
        return out;
    }

private:
    const std::vector<SpatialPoint>&            m_points;
    const std::vector<SpatialObservation>&      m_observations;
    const SpatialSettings&                      m_settings;
    Eigen::Vector3d                             m_origin;
    GeodPoint                                   m_geodetic{};
    Eigen::Matrix3d                             m_horizon;
    std::vector<std::optional<Eigen::Vector3d>> m_positions;
    std::vector<Eigen::Vector2d>                m_plan;

    /// Horizontal length of a slope distance, as well as the other measurements allow.
    [[nodiscard]] double horizontal(const SpatialObservation& distance) const
    {
        for (const SpatialObservation& o : m_observations) {
            if (o.type == Type::ZENITH
                && ((o.station == distance.station && o.target == distance.target)
                    || (o.station == distance.target && o.target == distance.station))) {
                return distance.value.x() * std::sin(o.value.x());
            }
        }
        return distance.value.x();
    }

    void plan()
    {
        std::vector<PlanPoint> points;
        for (std::size_t p = 0; p < m_points.size(); ++p) {
            PlanPoint q;
            q.id = m_points[p].id;
            if (m_positions[p]) q.position = (m_horizon * (*m_positions[p] - m_origin)).head<2>();
            points.push_back(std::move(q));
        }
        std::vector<PlanObservation> observations;
        for (const SpatialObservation& o : m_observations) {
            PlanObservation q{};
            q.station      = o.station;
            q.target       = o.target;
            q.secondTarget = o.secondTarget;
            q.set          = o.set;
            q.value.x()    = o.value.x();
            switch (o.type) {
                case Type::DISTANCE:
                    q.type      = PlanObservationType::DISTANCE;
                    q.value.x() = horizontal(o);
                    break;
                case Type::DIRECTION: q.type = PlanObservationType::DIRECTION; break;
                case Type::ANGLE:     q.type = PlanObservationType::ANGLE; break;
                case Type::AZIMUTH:   q.type = PlanObservationType::BEARING; break;
                case Type::VECTOR:
                    q.type  = PlanObservationType::VECTOR;
                    q.value = (m_horizon * o.axes.transpose() * o.value).head<2>();
                    break;
                case Type::ZENITH:
                case Type::HEIGHT: continue;
            }
            observations.push_back(q);
        }
        m_plan = approximatePositions(points, observations);
    }

    /// Point with the plan coordinates and an ellipsoidal height.
    [[nodiscard]] Eigen::Vector3d place(std::size_t p, double height) const
    {
        const Eigen::Vector2d& q = m_plan[p];
        Eigen::Vector3d        x;
        double                 u = height - m_geodetic.h - q.squaredNorm() / (2.0 * EARTH_RADIUS_M);
        for (int i = 0; i < HEIGHT_STEPS; ++i) {
            x  = m_origin + m_horizon.transpose() * Eigen::Vector3d(q.x(), q.y(), u);
            u += height - geodetic(x).h;
        }
        return x;
    }

    /// Ellipsoidal height of the target minus that of the station.
    [[nodiscard]] double rise(const SpatialObservation& o) const
    {
        if (o.type == Type::HEIGHT) {
            const auto geoid = [&](std::size_t p) {
                return geoidHeight(m_points[p], geodetic(place(p, m_geodetic.h)), m_settings);
            };
            return o.value.x() + geoid(o.target) - geoid(o.station);
        }
        const double s = (m_plan[o.target] - m_plan[o.station]).norm();
        return s / std::tan(o.value.x()) + o.instrumentHeight - o.targetHeight
               + (1.0 - m_settings.refraction) * s * s / (2.0 * EARTH_RADIUS_M);
    }

    /// True if at least one point was added.
    bool heights()
    {
        bool found = false;
        // Vectors first, they are accurate over any distance.
        for (const bool vectors : {true, false}) {
            for (const SpatialObservation& o : m_observations) {
                if ((o.type == Type::VECTOR) != vectors) continue;
                if (!vectors && o.type != Type::ZENITH && o.type != Type::HEIGHT) continue;
                auto& a = m_positions[o.station];
                auto& b = m_positions[o.target];
                if (a.has_value() == b.has_value()) continue;
                if (vectors) {
                    const Eigen::Vector3d v = o.axes.transpose() * o.value;
                    if (a) b = *a + v;
                    else a = *b - v;
                } else if (a) {
                    b = place(o.target, geodetic(*a).h + rise(o));
                } else {
                    a = place(o.station, geodetic(*b).h - rise(o));
                }
                found = true;
            }
            if (found) return true;
        }
        return false;
    }
};

// -----------------------------------------------------------------------------
//  Adjustment
// -----------------------------------------------------------------------------

class Adjustment : public NetworkCore<SpatialEstimate> {
public:
    Adjustment(const std::vector<SpatialPoint>& points,
               const std::vector<SpatialObservation>& observations, const SpatialSettings& settings,
               const std::vector<bool>& used, const std::vector<bool>& knownUsed,
               const std::vector<Eigen::Vector3d>& start)
        : NetworkCore(settings, start, observations.size())
        , m_points(points), m_observations(observations), m_spatial(settings)
    {
        for (std::size_t i = 0; i < observations.size(); ++i) {
            const SpatialObservation& o = observations[i];
            const int                 d = dimensionOf(o);
            addObservation(i, used[i], factorOf(o.covariance.topLeftCorner(d, d), nameOf(points, o, i)));
        }
        Eigen::Vector3d centre = Eigen::Vector3d::Zero();
        for (std::size_t p = 0; p < points.size(); ++p) {
            centre += start[p] / static_cast<double>(points.size());
            addPoint(points[p].id, points[p].role == NetworkPointRole::FIXED);
            if (settings.free || points[p].role != NetworkPointRole::WEIGHTED) continue;
            addKnown(p, knownUsed[p], factorOf(points[p].covariance, "Point '" + points[p].id + "'"));
        }
        const GeodPoint g = geodetic(centre);
        m_common          = ecefEnuRotMat(g.lat, g.lon);

        const auto count = [&](Type type) {
            std::size_t n = 0;
            for (std::size_t i = 0; i < observations.size(); ++i) n += used[i] && observations[i].type == type;
            return n;
        };
        const std::size_t vectors = count(Type::VECTOR);
        if (settings.free && count(Type::DISTANCE) + vectors == 0) {
            throw DataException("A free network needs distances or vectors, angles give no size.");
        }
        if (settings.free && count(Type::ZENITH) + count(Type::HEIGHT) + vectors == 0) {
            throw DataException("A free network in space needs zenith angles, height differences or "
                                "vectors. Use a horizontal network without them.");
        }
        if (settings.free && settings.estimateScale && count(Type::HEIGHT) + vectors == 0) {
            throw DataException("The scale of distances in a free network needs vectors or height "
                                "differences.");
        }
        for (std::size_t i = 0; i < observations.size(); ++i) {
            const SpatialObservation& o = observations[i];
            if (!used[i] || o.type != Type::DIRECTION) continue;
            addOrientation(o.set, azimuth(horizon(o.station), o.station, o.target) - o.value.x());
        }
        if (settings.estimateRefraction) {
            if (count(Type::ZENITH) == 0) {
                throw DataException("The coefficient of refraction needs zenith angles.");
            }
            m_refraction = addUnknown();
        }
        finishLayout(count(Type::DISTANCE) > 0);
        if (m_refraction >= 0) setValue(m_refraction, settings.refraction);
    }

private:
    const std::vector<SpatialPoint>&       m_points;
    const std::vector<SpatialObservation>& m_observations;
    const SpatialSettings&                 m_spatial;
    Eigen::Matrix3d                        m_common;          // horizon of the middle of the network
    Eigen::Index                           m_refraction{-1};

    [[nodiscard]] double refraction() const
    {
        return m_refraction >= 0 ? value(m_refraction) : m_spatial.refraction;
    }

    /// Rows: east, north and up of the plumb line at a point.
    [[nodiscard]] Eigen::Matrix3d horizon(std::size_t p) const
    {
        const GeodPoint        g = geodetic(position(p));
        const Eigen::Vector2d& d = m_points[p].deflection;
        return ecefEnuRotMat(g.lat + d.x() * RAD2DEG,
                             g.lon + d.y() * RAD2DEG / std::cos(g.lat / RAD2DEG));
    }

    /**
     * Horizon for the derivatives. In a free network all of them have the same one. Otherwise the
     * curvature of the Earth would show a shift or a turn of the whole network that no measurement
     * can determine. The misclosures always have the right horizon, so the result is not changed.
     */
    [[nodiscard]] Eigen::Matrix3d derivativeHorizon(const Eigen::Matrix3d& station) const
    {
        return m_settings.free ? m_common : station;
    }

    [[noreturn]] void failSame(std::size_t a, std::size_t b, const char* what) const
    {
        throw DataException("Points '" + m_points[a].id + "' and '" + m_points[b].id + "' " + what);
    }

    /// Checked difference of two points, horizontal = must not be above each other.
    [[nodiscard]] Eigen::Vector3d difference(const Eigen::Matrix3d& enu, std::size_t a, std::size_t b) const
    {
        const Eigen::Vector3d d = enu * (position(b) - position(a));
        if (!(d.head<2>().norm() > MIN_DISTANCE_M)) failSame(a, b, "have the same plan position.");
        return d;
    }

    [[nodiscard]] double azimuth(const Eigen::Matrix3d& enu, std::size_t a, std::size_t b) const
    {
        const Eigen::Vector3d d = difference(enu, a, b);
        return std::atan2(d.x(), d.y());
    }

    void addAzimuth(Linearised& out, const Eigen::Matrix3d& station, std::size_t a, std::size_t b,
                    double sign) const
    {
        const Eigen::Matrix3d    enu = derivativeHorizon(station);
        const Eigen::Vector3d    d   = difference(enu, a, b);
        const Eigen::RowVector3d local(d.y(), -d.x(), 0.0);
        addDerivative(out.design, 0, a, b, sign / d.head<2>().squaredNorm() * local * enu);
    }

    [[nodiscard]] Linearised linearise(const Row& r) const override
    {
        Linearised out = emptyRow(r);
        if (r.isKnown) {
            const Eigen::Vector3d& x = *m_points[r.source].position;
            const GeodPoint        g = geodetic(x);
            const Eigen::Matrix3d  enu = ecefEnuRotMat(g.lat, g.lon);
            out.misclosure = enu * (x - position(r.source));
            out.design.block<3, 3>(0, column(r.source)) = enu;
            return out;
        }
        const SpatialObservation& o = m_observations[r.source];
        switch (o.type) {
            case Type::VECTOR:
                out.misclosure = o.value - o.axes * (position(o.target) - position(o.station));
                for (int i = 0; i < 3; ++i) {
                    addDerivative(out.design, i, o.station, o.target, o.axes.row(i));
                }
                break;
            case Type::HEIGHT:
                levelled(out, o);
                break;
            case Type::DIRECTION: {
                const Eigen::Matrix3d enu = horizon(o.station);
                out.misclosure(0) =
                    wrap(o.value.x() + orientation(o.set) - azimuth(enu, o.station, o.target));
                addAzimuth(out, enu, o.station, o.target, 1.0);
                addOrientationDerivative(out, o.set);
                break;
            }
            case Type::AZIMUTH: {
                const Eigen::Matrix3d enu = horizon(o.station);
                out.misclosure(0) = wrap(o.value.x() - azimuth(enu, o.station, o.target));
                addAzimuth(out, enu, o.station, o.target, 1.0);
                break;
            }
            case Type::ANGLE: {
                const Eigen::Matrix3d enu = horizon(o.station);
                out.misclosure(0) = wrap(o.value.x() - (azimuth(enu, o.station, o.secondTarget)
                                                        - azimuth(enu, o.station, o.target)));
                addAzimuth(out, enu, o.station, o.secondTarget, 1.0);
                addAzimuth(out, enu, o.station, o.target, -1.0);
                break;
            }
            case Type::DISTANCE:
            case Type::ZENITH:
                sight(out, o);
                break;
        }
        return out;
    }

    void levelled(Linearised& out, const SpatialObservation& o) const
    {
        const auto height = [&](std::size_t p) {
            const GeodPoint g = geodetic(position(p));
            return g.h - geoidHeight(m_points[p], g, m_spatial);
        };
        const auto up = [&](std::size_t p) -> Eigen::RowVector3d {
            const GeodPoint g = geodetic(position(p));
            return derivativeHorizon(ecefEnuRotMat(g.lat, g.lon)).row(2);
        };
        out.misclosure(0) = o.value.x() - (height(o.target) - height(o.station));
        addPointDerivative(out.design, 0, o.target, up(o.target));
        addPointDerivative(out.design, 0, o.station, -up(o.station));
    }

    /// Slope distance or zenith angle from the instrument to the target.
    void sight(Linearised& out, const SpatialObservation& o) const
    {
        const Eigen::Matrix3d station = horizon(o.station);
        const Eigen::Vector3d d = position(o.target) - position(o.station)
                                  + o.targetHeight * horizon(o.target).row(2).transpose()
                                  - o.instrumentHeight * station.row(2).transpose();
        const double          s = d.norm();
        if (!(s > MIN_DISTANCE_M)) failSame(o.station, o.target, "have the same coordinates.");
        if (o.type == Type::DISTANCE) {
            const double k    = 1.0 + scale();
            out.misclosure(0) = o.value.x() - k * s;
            addDerivative(out.design, 0, o.station, o.target, k / s * d.transpose());
            addScale(out, s);
            return;
        }
        // The ray is an arc above the chord: the target appears higher.
        const Eigen::Vector3d local = station * d;
        const double          bend  = s / (2.0 * EARTH_RADIUS_M);
        out.misclosure(0) = o.value.x()
                            - (std::atan2(local.head<2>().norm(), local.z()) - refraction() * bend);
        const Eigen::Matrix3d enu = derivativeHorizon(station);
        const Eigen::Vector3d l   = enu * d;
        const double          sh  = l.head<2>().norm();
        if (!(sh > MIN_DISTANCE_M)) failSame(o.station, o.target, "have the same plan position.");
        const Eigen::RowVector3d byLocal(l.x() * l.z() / (sh * s * s), l.y() * l.z() / (sh * s * s),
                                         -sh / (s * s));
        addDerivative(out.design, 0, o.station, o.target, byLocal * enu);
        if (m_refraction >= 0) out.design(0, m_refraction) = -bend;
    }

    /// Shifts along the axes and rotations around the east, north and up of the middle.
    [[nodiscard]] Eigen::MatrixXd generators(const std::vector<Eigen::Vector3d>& positions) const override
    {
        Eigen::Vector3d centre = Eigen::Vector3d::Zero();
        for (const Eigen::Vector3d& p : positions) centre += p / static_cast<double>(positions.size());
        Eigen::MatrixXd g = Eigen::MatrixXd::Zero(unknowns(), GENERATORS);
        for (std::size_t p = 0; p < positions.size(); ++p) {
            const Eigen::Index    c = column(p);
            const Eigen::Vector3d d = positions[p] - centre;
            g.block<3, 3>(c, 0).setIdentity();
            for (int axis = 0; axis < 3; ++axis) {
                // Clockwise seen from above, as the azimuths.
                g.block<3, 1>(c, 3 + axis) = d.cross(m_common.row(axis).transpose());
            }
        }
        turnOrientations(g, GENERATORS - 1);
        return g;
    }

    void finishOthers(SpatialEstimate& e) const override
    {
        e.refraction      = refraction();
        e.sigmaRefraction = m_refraction >= 0 ? sigmaOf(m_refraction) : 0.0;
    }

    [[nodiscard]] std::string advice() const override
    {
        return std::string("Every point needs measurements that fix its plan position and its height, "
                           "and the network known points for its position, direction and height")
               + (m_settings.free ? "." : "; without them use a free network.");
    }
};

} // namespace

std::vector<Eigen::Vector3d> approximateSpatial(const std::vector<SpatialPoint>&       points,
                                                const std::vector<SpatialObservation>& observations,
                                                const SpatialSettings&                 settings)
{
    checkInput(points, observations);
    return SpatialResolver(points, observations, settings).run();
}

std::vector<SpatialObservation> expectedSpatial(const std::vector<SpatialPoint>& points,
                                                std::vector<SpatialObservation>  observations,
                                                const SpatialSettings&           settings)
{
    const std::vector<Eigen::Vector3d> start = approximateSpatial(points, observations, settings);
    const Adjustment network(points, observations, settings,
                             std::vector<bool>(observations.size(), true),
                             std::vector<bool>(points.size(), true), start);
    setExpectedValues(observations, network.expectedChanges(),
        [](const SpatialObservation& o) {
            return o.type == Type::DIRECTION || o.type == Type::ANGLE || o.type == Type::AZIMUTH;
        },
        [](const SpatialObservation& o) { return o.type == Type::DIRECTION; });
    return observations;
}

SpatialEstimate adjustSpatial(const std::vector<SpatialPoint>&       points,
                              const std::vector<SpatialObservation>& observations,
                              const SpatialSettings&                 settings)
{
    if (observations.empty()) throw DataException("The network has no measurements.");
    const std::vector<Eigen::Vector3d> start = approximateSpatial(points, observations, settings);
    return adjustWithoutOutliers<SpatialEstimate>(
        observations.size(), points.size(), settings.removeOutliers,
        [&](const std::vector<bool>& used, const std::vector<bool>& knownUsed) {
            return Adjustment(points, observations, settings, used, knownUsed, start).run();
        });
}

} // namespace loki::geodesy
