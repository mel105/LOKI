#include <loki/geodesy/horizontalAdjustment.hpp>

#include "networkCore.hpp"

#include <loki/core/exceptions.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <numbers>
#include <utility>

using namespace loki;

namespace loki::geodesy {

namespace {

constexpr double MIN_DISTANCE_M = 1.0e-3;
constexpr double MIN_CROSSING   = 0.05;        // sine of the angle of two intersected bearings
constexpr int    GENERATORS     = 4;           // two shifts, rotation, scale

double bearingOf(const Eigen::Vector2d& d) { return std::atan2(d.x(), d.y()); }

Eigen::Vector2d unitVector(double bearing) { return {std::sin(bearing), std::cos(bearing)}; }

int dimensionOf(const PlanObservation& o) { return o.type == PlanObservationType::VECTOR ? 2 : 1; }

std::string nameOf(const std::vector<PlanPoint>& points, const PlanObservation& o, std::size_t i)
{
    return "Measurement " + std::to_string(i + 1) + " (" + points[o.station].id + " - "
           + points[o.target].id + ")";
}

void checkInput(const std::vector<PlanPoint>& points,
                const std::vector<PlanObservation>& observations)
{
    for (const PlanPoint& p : points) {
        if (p.role != PlanPointRole::NEW && !p.position) {
            throw DataException("Known point '" + p.id + "' has no coordinates.");
        }
        if (p.position && !p.position->allFinite()) {
            throw DataException("Point '" + p.id + "': wrong coordinates.");
        }
    }
    for (std::size_t i = 0; i < observations.size(); ++i) {
        const PlanObservation& o       = observations[i];
        const bool             isAngle = o.type == PlanObservationType::ANGLE;
        if (std::max({o.station, o.target, isAngle ? o.secondTarget : 0}) >= points.size()) {
            throw DataException("Measurement " + std::to_string(i + 1)
                                + " has a point that does not exist.");
        }
        if (o.station == o.target
            || (isAngle && (o.secondTarget == o.station || o.secondTarget == o.target))) {
            throw DataException(nameOf(points, o, i) + " has the same point twice.");
        }
        if (!o.value.allFinite()
            || (o.type == PlanObservationType::DISTANCE && !(o.value.x() > 0.0))) {
            throw DataException(nameOf(points, o, i) + ": wrong value.");
        }
    }
}

// -----------------------------------------------------------------------------
//  Approximate coordinates
// -----------------------------------------------------------------------------

/// Known coordinates and orientations, extended step by step.
class Resolver {
public:
    Resolver(const std::vector<PlanPoint>& points, const std::vector<PlanObservation>& observations)
        : m_observations(observations)
    {
        for (const PlanPoint& p : points) m_positions.push_back(p.position);
        std::size_t sets = 0;
        for (const PlanObservation& o : observations) {
            if (o.type == PlanObservationType::DIRECTION) sets = std::max(sets, o.set + 1);
        }
        m_orientations.resize(sets);
    }

    void run()
    {
        // The most accurate ways first; every new point may open them for the others.
        while (vectors() || (orient(), polar()) || intersections() || freeStations()) {}
    }

    [[nodiscard]] const std::vector<std::optional<Eigen::Vector2d>>& positions() const
    {
        return m_positions;
    }
    [[nodiscard]] const std::vector<std::optional<double>>& orientations()
    {
        orient();
        return m_orientations;
    }

private:
    const std::vector<PlanObservation>&         m_observations;
    std::vector<std::optional<Eigen::Vector2d>> m_positions;
    std::vector<std::optional<double>>          m_orientations;

    struct Ray {
        std::size_t from;
        std::size_t to;
        double      bearing;
    };

    bool vectors()
    {
        bool found = false;
        for (const PlanObservation& o : m_observations) {
            if (o.type != PlanObservationType::VECTOR) continue;
            auto& a = m_positions[o.station];
            auto& b = m_positions[o.target];
            if (a.has_value() == b.has_value()) continue;
            if (a) b = *a + o.value;
            else a = *b - o.value;
            found = true;
        }
        return found;
    }

    void orient()
    {
        std::vector<Eigen::Vector2d> sum(m_orientations.size(), Eigen::Vector2d::Zero());
        for (const PlanObservation& o : m_observations) {
            if (o.type != PlanObservationType::DIRECTION) continue;
            if (!m_positions[o.station] || !m_positions[o.target]) continue;
            // Far targets orient better.
            const Eigen::Vector2d d = *m_positions[o.target] - *m_positions[o.station];
            sum[o.set] += d.norm() * unitVector(bearingOf(d) - o.value.x());
        }
        for (std::size_t s = 0; s < sum.size(); ++s) {
            if (sum[s].norm() > 0.0) m_orientations[s] = bearingOf(sum[s]);
        }
    }

    /// Oriented lines between a known and an unknown point.
    [[nodiscard]] std::vector<Ray> rays() const
    {
        std::vector<Ray> out;
        const auto add = [&](std::size_t from, std::size_t to, double bearing) {
            if (m_positions[from] && !m_positions[to]) out.push_back({from, to, bearing});
            if (m_positions[to] && !m_positions[from]) {
                out.push_back({to, from, bearing + std::numbers::pi});
            }
        };
        for (const PlanObservation& o : m_observations) {
            if (o.type == PlanObservationType::BEARING) add(o.station, o.target, o.value.x());
            if (o.type == PlanObservationType::DIRECTION && m_orientations[o.set]) {
                add(o.station, o.target, *m_orientations[o.set] + o.value.x());
            }
            if (o.type == PlanObservationType::ANGLE && m_positions[o.station]) {
                const Eigen::Vector2d& s = *m_positions[o.station];
                if (m_positions[o.target]) {
                    add(o.station, o.secondTarget,
                        bearingOf(*m_positions[o.target] - s) + o.value.x());
                } else if (m_positions[o.secondTarget]) {
                    add(o.station, o.target,
                        bearingOf(*m_positions[o.secondTarget] - s) - o.value.x());
                }
            }
        }
        return out;
    }

    [[nodiscard]] std::optional<double> distance(std::size_t a, std::size_t b) const
    {
        for (const PlanObservation& o : m_observations) {
            if (o.type == PlanObservationType::DISTANCE
                && ((o.station == a && o.target == b) || (o.station == b && o.target == a))) {
                return o.value.x();
            }
        }
        return std::nullopt;
    }

    bool polar()
    {
        for (const Ray& r : rays()) {
            const auto s = distance(r.from, r.to);
            if (!s) continue;
            m_positions[r.to] = *m_positions[r.from] + *s * unitVector(r.bearing);
            return true;
        }
        return false;
    }

    /// The pair of bearings with the best crossing.
    bool intersections()
    {
        const std::vector<Ray> all  = rays();
        double                 best = MIN_CROSSING;
        std::size_t            point = 0;
        Eigen::Vector2d        position;
        for (std::size_t i = 0; i < all.size(); ++i) {
            for (std::size_t k = i + 1; k < all.size(); ++k) {
                if (all[i].to != all[k].to || all[i].from == all[k].from) continue;
                const Eigen::Vector2d u = unitVector(all[i].bearing);
                const Eigen::Vector2d v = unitVector(all[k].bearing);
                const double          crossing = u.x() * v.y() - u.y() * v.x();
                if (!(std::abs(crossing) > best)) continue;
                const Eigen::Vector2d d = *m_positions[all[k].from] - *m_positions[all[i].from];
                const double          s = (d.x() * v.y() - d.y() * v.x()) / crossing;
                if (!(s > 0.0)) continue;           // behind the point
                best     = std::abs(crossing);
                point    = all[i].to;
                position = *m_positions[all[i].from] + s * u;
            }
        }
        if (!(best > MIN_CROSSING)) return false;
        m_positions[point] = position;
        return true;
    }

    /// Station with directions of one set and distances to two known points.
    bool freeStations()
    {
        for (const PlanObservation& a : m_observations) {
            if (a.type != PlanObservationType::DIRECTION || m_positions[a.station]
                || !m_positions[a.target]) continue;
            const auto da = distance(a.station, a.target);
            if (!da) continue;
            for (const PlanObservation& b : m_observations) {
                if (b.type != PlanObservationType::DIRECTION || b.set != a.set
                    || b.target == a.target || !m_positions[b.target]) continue;
                const auto db = distance(b.station, b.target);
                if (!db) continue;
                const Eigen::Vector2d pa    = *da * unitVector(a.value.x());
                const Eigen::Vector2d local = *db * unitVector(b.value.x()) - pa;
                const Eigen::Vector2d d     = *m_positions[b.target] - *m_positions[a.target];
                if (!(local.norm() > MIN_DISTANCE_M && d.norm() > MIN_DISTANCE_M)) continue;
                const double turn = bearingOf(d) - bearingOf(local);
                m_positions[a.station] =
                    *m_positions[a.target] - *da * unitVector(a.value.x() + turn);
                return true;
            }
        }
        return false;
    }
};

// -----------------------------------------------------------------------------
//  Adjustment
// -----------------------------------------------------------------------------

class Adjustment : public NetworkCore<HorizontalEstimate> {
public:
    Adjustment(const std::vector<PlanPoint>& points, const std::vector<PlanObservation>& observations,
               const HorizontalSettings& settings, const std::vector<bool>& used,
               const std::vector<bool>& knownUsed, const std::vector<Eigen::Vector2d>& start)
        : NetworkCore(settings, start, observations.size())
        , m_points(points), m_observations(observations)
    {
        for (std::size_t i = 0; i < observations.size(); ++i) {
            const PlanObservation& o = observations[i];
            const int              d = dimensionOf(o);
            addObservation(i, used[i], factorOf(o.covariance.topLeftCorner(d, d), nameOf(points, o, i)));
        }
        for (std::size_t p = 0; p < points.size(); ++p) {
            addPoint(points[p].id, points[p].role == PlanPointRole::FIXED);
            if (settings.free || points[p].role != PlanPointRole::WEIGHTED) continue;
            addKnown(p, knownUsed[p], factorOf(points[p].covariance, "Point '" + points[p].id + "'"));
        }
        bool distances = false;
        for (std::size_t i = 0; i < observations.size(); ++i) {
            if (!used[i]) continue;
            const PlanObservation& o = observations[i];
            distances = distances || o.type == PlanObservationType::DISTANCE;
            if (o.type != PlanObservationType::DIRECTION) continue;
            addOrientation(o.set, bearingOf(difference(o.station, o.target)) - o.value.x());
        }
        finishLayout(distances);
    }

private:
    const std::vector<PlanPoint>&       m_points;
    const std::vector<PlanObservation>& m_observations;

    [[nodiscard]] Eigen::Vector2d difference(std::size_t a, std::size_t b) const
    {
        const Eigen::Vector2d d = position(b) - position(a);
        if (!(d.norm() > MIN_DISTANCE_M)) {
            throw DataException("Points '" + m_points[a].id + "' and '" + m_points[b].id
                                + "' have the same coordinates.");
        }
        return d;
    }

    [[nodiscard]] Linearised linearise(const Row& r) const override
    {
        Linearised out = emptyRow(r);
        if (r.isKnown) {
            out.misclosure = *m_points[r.source].position - position(r.source);
            out.design.block<2, 2>(0, column(r.source)).setIdentity();
            return out;
        }
        const PlanObservation& o = m_observations[r.source];
        if (o.type == PlanObservationType::VECTOR) {
            out.misclosure = o.value - (position(o.target) - position(o.station));
            addDerivative(out.design, 0, o.station, o.target, {1.0, 0.0});
            addDerivative(out.design, 1, o.station, o.target, {0.0, 1.0});
            return out;
        }
        const Eigen::Vector2d d = difference(o.station, o.target);
        const double          s = d.norm();
        const auto byBearing = [](const Eigen::Vector2d& v) {
            return Eigen::RowVector2d(v.y() / v.squaredNorm(), -v.x() / v.squaredNorm());
        };
        switch (o.type) {
            case PlanObservationType::DISTANCE: {
                const double k = 1.0 + scale();
                out.misclosure.x() = o.value.x() - k * s;
                addDerivative(out.design, 0, o.station, o.target, k * d.transpose() / s);
                addScale(out, s);
                break;
            }
            case PlanObservationType::DIRECTION: {
                out.misclosure.x() = wrap(o.value.x() + orientation(o.set) - bearingOf(d));
                addDerivative(out.design, 0, o.station, o.target, byBearing(d));
                addOrientationDerivative(out, o.set);
                break;
            }
            case PlanObservationType::ANGLE: {
                const Eigen::Vector2d e = difference(o.station, o.secondTarget);
                out.misclosure.x() = wrap(o.value.x() - (bearingOf(e) - bearingOf(d)));
                addDerivative(out.design, 0, o.station, o.secondTarget, byBearing(e));
                addDerivative(out.design, 0, o.station, o.target, -byBearing(d));
                break;
            }
            case PlanObservationType::BEARING:
            case PlanObservationType::VECTOR:
                out.misclosure.x() = wrap(o.value.x() - bearingOf(d));
                addDerivative(out.design, 0, o.station, o.target, byBearing(d));
                break;
        }
        return out;
    }

    /**
     * Shifts, rotation and scale of the whole network as changes of the unknowns.
     * The rotation turns the orientations too, the scale changes the scale of the distances.
     */
    [[nodiscard]] Eigen::MatrixXd generators(const std::vector<Eigen::Vector2d>& positions) const override
    {
        Eigen::Vector2d centre = Eigen::Vector2d::Zero();
        for (const Eigen::Vector2d& p : positions) centre += p / static_cast<double>(positions.size());
        Eigen::MatrixXd g = Eigen::MatrixXd::Zero(unknowns(), GENERATORS);
        for (std::size_t p = 0; p < positions.size(); ++p) {
            const Eigen::Index    c = column(p);
            const Eigen::Vector2d d = positions[p] - centre;
            if (c < 0) continue;
            g(c, 0)     = 1.0;
            g(c + 1, 1) = 1.0;
            g.block<2, 1>(c, 2) << d.y(), -d.x();       // clockwise, as the bearings
            g.block<2, 1>(c, 3) = d;
        }
        turnOrientations(g, 2);
        scaleDistances(g, 3);
        return g;
    }

    [[nodiscard]] std::string advice() const override
    {
        return std::string("Every point needs two measurements that cross, and the network two known "
                           "points, or one with a bearing and a distance or a vector")
               + (m_settings.free ? "." : "; without them use a free network.");
    }
};

} // namespace

std::vector<Eigen::Vector2d> approximatePositions(const std::vector<PlanPoint>&       points,
                                                  const std::vector<PlanObservation>& observations)
{
    checkInput(points, observations);
    Resolver resolver(points, observations);
    resolver.run();
    std::vector<Eigen::Vector2d> out;
    for (std::size_t p = 0; p < points.size(); ++p) {
        if (!resolver.positions()[p]) {
            throw DataException("Point '" + points[p].id + "': approximate coordinates cannot be "
                                "computed from the measurements, give them in the file with the "
                                "points.");
        }
        out.push_back(*resolver.positions()[p]);
    }
    return out;
}

std::vector<PlanObservation> expectedHorizontal(const std::vector<PlanPoint>& points,
                                                std::vector<PlanObservation>  observations,
                                                const HorizontalSettings&     settings)
{
    const std::vector<Eigen::Vector2d> start = approximatePositions(points, observations);
    const Adjustment network(points, observations, settings,
                             std::vector<bool>(observations.size(), true),
                             std::vector<bool>(points.size(), true), start);
    setExpectedValues(observations, network.expectedChanges(),
        [](const PlanObservation& o) {
            return o.type != PlanObservationType::DISTANCE && o.type != PlanObservationType::VECTOR;
        },
        [](const PlanObservation& o) { return o.type == PlanObservationType::DIRECTION; });
    return observations;
}

HorizontalEstimate adjustHorizontal(const std::vector<PlanPoint>&       points,
                                    const std::vector<PlanObservation>& observations,
                                    const HorizontalSettings&           settings)
{
    if (observations.empty()) throw DataException("The network has no measurements.");
    const std::vector<Eigen::Vector2d> start = approximatePositions(points, observations);
    return adjustWithoutOutliers<HorizontalEstimate>(
        observations.size(), points.size(), settings.removeOutliers,
        [&](const std::vector<bool>& used, const std::vector<bool>& knownUsed) {
            return Adjustment(points, observations, settings, used, knownUsed, start).run();
        });
}

} // namespace loki::geodesy
