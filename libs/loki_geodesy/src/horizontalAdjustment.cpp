#include <loki/geodesy/horizontalAdjustment.hpp>

#include "networkTests.hpp"

#include <loki/core/exceptions.hpp>
#include <loki/stats/distributions.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <numbers>
#include <utility>

using namespace loki;

namespace loki::geodesy {

namespace {

constexpr double NOT_A_NUMBER   = std::numeric_limits<double>::quiet_NaN();
constexpr double FULL_CIRCLE    = 2.0 * std::numbers::pi;
constexpr double CONVERGENCE_M  = 1.0e-7;
constexpr int    MAX_ITERATIONS = 50;
constexpr double MIN_RCOND      = 1.0e-13;     // of the scaled normal matrix
constexpr double NULL_NORM      = 1.0e-16;     // squared effect of a shift, rotation, scale that is free
constexpr double MIN_DISTANCE_M = 1.0e-3;
constexpr double MIN_CROSSING   = 0.05;        // sine of the angle of two intersected bearings
constexpr double SAME_CORRECTION = 1.0e-6;     // 1 - correlation of values that cannot be separated
constexpr int    GENERATORS     = 4;           // two shifts, rotation, scale

Eigen::Index idx(std::size_t i) { return static_cast<Eigen::Index>(i); }

double wrap(double angle) { return std::remainder(angle, FULL_CIRCLE); }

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

/// Lower Cholesky factor of a covariance of one or two values.
Eigen::MatrixXd factorOf(const Eigen::Matrix2d& covariance, int dimension, const std::string& name)
{
    const Eigen::MatrixXd             c = covariance.topLeftCorner(dimension, dimension);
    const Eigen::LLT<Eigen::MatrixXd> llt(c);
    const Eigen::MatrixXd             l = llt.matrixL();
    if (llt.info() != Eigen::Success || !l.allFinite() || !(l.diagonal().minCoeff() > 0.0)) {
        throw DataException(name + ": the accuracy must be positive.");
    }
    return l;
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

/// Places of the unknowns: coordinates of the points, orientations, scale.
struct Layout {
    std::vector<Eigen::Index> point;            // column of E, -1 for a fixed point
    std::vector<Eigen::Index> set;              // -1 for a set without used readings
    Eigen::Index              scale{-1};
    Eigen::Index              coordinates{0};
    Eigen::Index              count{0};
};

struct State {
    std::vector<Eigen::Vector2d> positions;
    std::vector<double>          orientations;
    double                       scale{0.0};
};

/// Block of rows of one measurement or of one known point, divided by its accuracy.
struct Row {
    const PlanObservation* observation;         // nullptr for a known point
    std::size_t            point;               // the known point
    int                    dimension;
    Eigen::MatrixXd        factor;              // lower Cholesky factor of the covariance
    PlanResidual*          result;
};

/// Computed value and derivatives of a measurement.
struct Linearised {
    Eigen::Vector2d misclosure;                 // measured minus computed
    Eigen::MatrixXd design;                     // dimension x unknowns
};

class Adjustment {
public:
    Adjustment(const std::vector<PlanPoint>& points, const std::vector<PlanObservation>& observations,
               const HorizontalSettings& settings, const std::vector<bool>& used,
               const std::vector<bool>& knownUsed, const std::vector<Eigen::Vector2d>& start)
        : m_points(points), m_observations(observations), m_settings(settings)
    {
        m_estimate.approximate = start;
        m_estimate.observations.resize(observations.size());
        m_estimate.known.resize(points.size());
        m_state.positions = start;
        for (std::size_t i = 0; i < observations.size(); ++i) {
            const PlanObservation& o = observations[i];
            PlanResidual&          r = m_estimate.observations[i];
            r.used      = used[i];
            r.dimension = dimensionOf(o);
            m_rows.push_back({&o, 0, r.dimension,
                              factorOf(o.covariance, r.dimension, nameOf(points, o, i)), &r});
        }
        for (std::size_t p = 0; p < points.size(); ++p) {
            if (settings.free || points[p].role != PlanPointRole::WEIGHTED) continue;
            PlanResidual& r = m_estimate.known[p].emplace();
            r.used      = knownUsed[p];
            r.dimension = 2;
            m_rows.push_back({nullptr, p, 2,
                              factorOf(points[p].covariance, 2, "Point '" + points[p].id + "'"),
                              &r});
        }
        makeLayout();
        startOrientations();
    }

    HorizontalEstimate run()
    {
        for (int i = 1; i <= MAX_ITERATIONS; ++i) {
            const double change    = iterate();
            m_estimate.iterations  = i;
            if (!std::isfinite(change)) break;
            if (change < CONVERGENCE_M) {
                finish();
                return std::move(m_estimate);
            }
        }
        throw ConvergenceException("The adjustment of the network did not converge. Give better "
                                   "approximate coordinates or check the measurements for a very "
                                   "large error.");
    }

private:
    const std::vector<PlanPoint>&       m_points;
    const std::vector<PlanObservation>& m_observations;
    const HorizontalSettings&           m_settings;
    HorizontalEstimate                  m_estimate;
    std::vector<Row>                    m_rows;
    Layout                              m_layout;
    State                               m_state;
    Eigen::MatrixXd                     m_design;       // of the used rows, scaled by accuracy
    Eigen::VectorXd                     m_misclosure;
    Eigen::MatrixXd                     m_cofactor;     // of the unknowns

    void makeLayout()
    {
        m_layout.point.assign(m_points.size(), -1);
        for (std::size_t p = 0; p < m_points.size(); ++p) {
            if (!m_settings.free && m_points[p].role == PlanPointRole::FIXED) continue;
            m_layout.point[p] = m_layout.count;
            m_layout.count += 2;
        }
        m_layout.coordinates = m_layout.count;
        bool distances = false;
        for (const Row& r : m_rows) {
            if (!r.observation || !r.result->used) continue;
            const PlanObservation& o = *r.observation;
            distances = distances || o.type == PlanObservationType::DISTANCE;
            if (o.type != PlanObservationType::DIRECTION) continue;
            if (o.set >= m_layout.set.size()) m_layout.set.resize(o.set + 1, -1);
            if (m_layout.set[o.set] < 0) m_layout.set[o.set] = m_layout.count++;
        }
        if (m_settings.estimateScale) {
            if (!distances) throw DataException("The scale of distances needs measured distances.");
            m_layout.scale = m_layout.count++;
        }
        m_estimate.unknowns = static_cast<std::size_t>(m_layout.count);
        if (m_layout.coordinates == 0) {
            throw DataException("All points are fixed, there is nothing to compute.");
        }
    }

    void startOrientations()
    {
        std::vector<Eigen::Vector2d> sum(m_layout.set.size(), Eigen::Vector2d::Zero());
        for (const Row& r : m_rows) {
            if (!r.observation || !r.result->used
                || r.observation->type != PlanObservationType::DIRECTION) continue;
            const PlanObservation& o = *r.observation;
            const Eigen::Vector2d  d = m_state.positions[o.target] - m_state.positions[o.station];
            sum[o.set] += unitVector(bearingOf(d) - o.value.x());
        }
        for (const Eigen::Vector2d& s : sum) m_state.orientations.push_back(bearingOf(s));
    }

    /// Adds sign * derivative of the bearing or distance a -> b to the row.
    void addDerivative(Eigen::MatrixXd& design, int row, std::size_t a, std::size_t b,
                       const Eigen::RowVector2d& byTarget) const
    {
        if (m_layout.point[b] >= 0) design.block<1, 2>(row, m_layout.point[b]) += byTarget;
        if (m_layout.point[a] >= 0) design.block<1, 2>(row, m_layout.point[a]) -= byTarget;
    }

    [[nodiscard]] Eigen::Vector2d difference(std::size_t a, std::size_t b) const
    {
        const Eigen::Vector2d d = m_state.positions[b] - m_state.positions[a];
        if (!(d.norm() > MIN_DISTANCE_M)) {
            throw DataException("Points '" + m_points[a].id + "' and '" + m_points[b].id
                                + "' have the same coordinates.");
        }
        return d;
    }

    [[nodiscard]] Linearised linearise(const Row& r) const
    {
        Linearised out{Eigen::Vector2d::Zero(), Eigen::MatrixXd::Zero(r.dimension, m_layout.count)};
        if (!r.observation) {
            out.misclosure = *m_points[r.point].position - m_state.positions[r.point];
            out.design.block<2, 2>(0, m_layout.point[r.point]).setIdentity();
            return out;
        }
        const PlanObservation& o = *r.observation;
        if (o.type == PlanObservationType::VECTOR) {
            out.misclosure = o.value - (m_state.positions[o.target] - m_state.positions[o.station]);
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
                const double scale = 1.0 + m_state.scale;
                out.misclosure.x() = o.value.x() - scale * s;
                addDerivative(out.design, 0, o.station, o.target, scale * d.transpose() / s);
                if (m_layout.scale >= 0) out.design(0, m_layout.scale) = s;
                break;
            }
            case PlanObservationType::DIRECTION: {
                const bool   known       = o.set < m_layout.set.size() && m_layout.set[o.set] >= 0;
                const double orientation = known ? m_state.orientations[o.set] : NOT_A_NUMBER;
                out.misclosure.x() = wrap(o.value.x() + orientation - bearingOf(d));
                addDerivative(out.design, 0, o.station, o.target, byBearing(d));
                if (known) out.design(0, m_layout.set[o.set]) = -1.0;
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

    /// Row divided by its accuracy.
    [[nodiscard]] Linearised weighted(const Row& r) const
    {
        Linearised l   = linearise(r);
        const auto low = r.factor.triangularView<Eigen::Lower>();
        l.design       = low.solve(l.design).eval();
        l.misclosure.head(r.dimension) = low.solve(l.misclosure.head(r.dimension)).eval();
        return l;
    }

    /**
     * Shifts, rotation and scale of the whole network as changes of the unknowns.
     * The rotation turns the orientations too, the scale changes the scale of the distances.
     */
    [[nodiscard]] Eigen::MatrixXd generators(const std::vector<Eigen::Vector2d>& positions) const
    {
        Eigen::Vector2d centre = Eigen::Vector2d::Zero();
        for (const Eigen::Vector2d& p : positions) centre += p / static_cast<double>(positions.size());
        Eigen::MatrixXd g = Eigen::MatrixXd::Zero(m_layout.count, GENERATORS);
        for (std::size_t p = 0; p < positions.size(); ++p) {
            const Eigen::Index    c = m_layout.point[p];
            const Eigen::Vector2d d = positions[p] - centre;
            if (c < 0) continue;
            g(c, 0)     = 1.0;
            g(c + 1, 1) = 1.0;
            g.block<2, 1>(c, 2) << d.y(), -d.x();       // clockwise, as the bearings
            g.block<2, 1>(c, 3) = d;
        }
        for (const Eigen::Index c : m_layout.set) {
            if (c >= 0) g(c, 2) = 1.0;
        }
        if (m_layout.scale >= 0) g(m_layout.scale, 3) = -(1.0 + m_state.scale);
        return g;
    }

    /// Name of the point that the weakest combination of the unknowns moves most.
    [[nodiscard]] std::string weakestPoint(const Eigen::VectorXd& change) const
    {
        double      largest = -1.0;
        std::size_t point   = 0;
        for (std::size_t p = 0; p < m_points.size(); ++p) {
            if (m_layout.point[p] < 0) continue;
            const double size = change.segment<2>(m_layout.point[p]).norm();
            if (size > largest) { largest = size; point = p; }
        }
        return m_points[point].id;
    }

    /// One Gauss-Newton step; returns the largest change of a coordinate [m].
    double iterate()
    {
        Eigen::Index rows = 0;
        for (const Row& r : m_rows) rows += r.result->used ? r.dimension : 0;
        m_design.resize(rows, m_layout.count);
        m_misclosure.resize(rows);
        Eigen::Index at = 0;
        for (const Row& r : m_rows) {
            if (!r.result->used) continue;
            const Linearised l = weighted(r);
            m_design.middleRows(at, r.dimension)    = l.design;
            m_misclosure.segment(at, r.dimension) = l.misclosure.head(r.dimension);
            at += r.dimension;
        }

        // Metres, radians and the scale have columns of very different size.
        const Eigen::VectorXd norms = m_design.colwise().norm().transpose();
        for (std::size_t p = 0; p < m_points.size(); ++p) {
            const Eigen::Index c = m_layout.point[p];
            if (c >= 0 && !(norms.segment<2>(c).norm() > 0.0)) throw undetermined(m_points[p].id);
        }
        const double          floor = norms.maxCoeff() * 1.0e-12;
        const Eigen::VectorXd size  = norms.cwiseMax(floor);
        const Eigen::MatrixXd a     = m_design * size.cwiseInverse().asDiagonal();
        Eigen::MatrixXd       normal = a.transpose() * a;
        Eigen::VectorXd       right  = a.transpose() * m_misclosure;
        Eigen::MatrixXd       freedom;         // changes that no measurement sees
        Eigen::MatrixXd       datum;           // their part that must stay zero
        if (m_settings.free) {
            const Eigen::MatrixXd current = size.asDiagonal() * generators(m_state.positions);
            const Eigen::VectorXd scaleOf = current.colwise().norm().cwiseInverse().transpose();
            const Eigen::MatrixXd unit    = current * scaleOf.asDiagonal();
            const Eigen::MatrixXd seen    = a * unit;
            const Eigen::SelfAdjointEigenSolver<Eigen::MatrixXd> eigen(seen.transpose() * seen);
            int defect = 0;
            while (defect < GENERATORS && eigen.eigenvalues()(defect) < NULL_NORM * static_cast<double>(rows)) {
                ++defect;
            }
            m_estimate.defect = defect;
            const Eigen::MatrixXd mix = eigen.eigenvectors().leftCols(defect);
            freedom = unit * mix;
            // The nearest solution to the approximate coordinates.
            Eigen::MatrixXd start = generators(m_estimate.approximate);
            start.bottomRows(m_layout.count - m_layout.coordinates).setZero();
            datum = size.cwiseInverse().asDiagonal() * start * scaleOf.asDiagonal() * mix;
            const Eigen::VectorXd length = datum.colwise().norm().transpose();
            datum = (datum * length.cwiseInverse().asDiagonal()).eval();
            Eigen::VectorXd back = Eigen::VectorXd::Zero(m_layout.count);
            for (std::size_t p = 0; p < m_points.size(); ++p) {
                back.segment<2>(m_layout.point[p]) =
                    m_estimate.approximate[p] - m_state.positions[p];
            }
            normal += datum * datum.transpose();
            right  += datum * (datum.transpose() * (size.asDiagonal() * back));
        }
        const Eigen::SelfAdjointEigenSolver<Eigen::MatrixXd> eigen(normal);
        const Eigen::VectorXd& values = eigen.eigenvalues();
        if (!values.allFinite()) return NOT_A_NUMBER;
        if (!(values(0) > MIN_RCOND * values(values.size() - 1))) {
            throw undetermined(weakestPoint(size.cwiseInverse().asDiagonal() * eigen.eigenvectors().col(0)));
        }
        Eigen::MatrixXd inverse =
            eigen.eigenvectors() * values.cwiseInverse().asDiagonal() * eigen.eigenvectors().transpose();
        const Eigen::VectorXd step = size.cwiseInverse().asDiagonal() * (inverse * right);
        if (freedom.cols() > 0) {
            // The datum has no variance: it is a condition, not a measurement.
            const Eigen::MatrixXd k = datum.transpose() * freedom;
            const Eigen::MatrixXd kInverse = k.fullPivLu().inverse();
            inverse -= freedom * kInverse * kInverse.transpose() * freedom.transpose();
        }
        m_cofactor = size.cwiseInverse().asDiagonal() * inverse * size.cwiseInverse().asDiagonal();

        double change = 0.0;
        for (std::size_t p = 0; p < m_points.size(); ++p) {
            if (m_layout.point[p] < 0) continue;
            const Eigen::Vector2d d = step.segment<2>(m_layout.point[p]);
            m_state.positions[p] += d;
            change = std::max(change, d.cwiseAbs().maxCoeff());
        }
        for (std::size_t s = 0; s < m_layout.set.size(); ++s) {
            if (m_layout.set[s] >= 0) m_state.orientations[s] += step(m_layout.set[s]);
        }
        if (m_layout.scale >= 0) m_state.scale += step(m_layout.scale);
        return change;
    }

    [[nodiscard]] DataException undetermined(const std::string& point) const
    {
        return DataException("The measurements do not determine the network, see point '" + point
                             + "'. Every point needs two measurements that cross, and the network "
                               "two known points, or one with a bearing and a distance or a vector"
                             + (m_settings.free ? "." : "; without them use a free network."));
    }

    void finish()
    {
        HorizontalEstimate& e = m_estimate;
        e.positions = m_state.positions;

        std::vector<Linearised> all;
        double                  vTPv = 0.0;
        int                     count = 0;
        for (const Row& r : m_rows) {
            all.push_back(weighted(r));
            if (!r.result->used) continue;
            vTPv  += all.back().misclosure.head(r.dimension).squaredNorm();
            count += r.dimension;
        }
        e.dof          = count - static_cast<int>(m_layout.count) + e.defect;
        e.sigma0       = e.dof > 0 ? std::sqrt(vTPv / e.dof) : NOT_A_NUMBER;
        e.globalPValue = NOT_A_NUMBER;
        if (e.dof > 0) {
            const double lower = stats::chi2Cdf(vTPv, e.dof);
            e.globalPValue     = 2.0 * std::min(lower, 1.0 - lower);
            if (m_settings.scaleBySigma0) e.varianceFactor = e.sigma0 * e.sigma0;
        }

        const std::size_t n = m_points.size();
        e.covariance        = Eigen::MatrixXd::Zero(idx(2 * n), idx(2 * n));
        for (std::size_t p = 0; p < n; ++p) {
            for (std::size_t q = 0; q < n; ++q) {
                if (m_layout.point[p] < 0 || m_layout.point[q] < 0) continue;
                e.covariance.block<2, 2>(idx(2 * p), idx(2 * q)) =
                    e.varianceFactor
                    * m_cofactor.block<2, 2>(m_layout.point[p], m_layout.point[q]);
            }
        }
        const auto sigmaOf = [&](Eigen::Index c) {
            return std::sqrt(e.varianceFactor * std::max(0.0, m_cofactor(c, c)));
        };
        for (std::size_t s = 0; s < m_layout.set.size(); ++s) {
            const bool used = m_layout.set[s] >= 0;
            const double o  = m_state.orientations[s];
            e.orientations.push_back(used ? o - FULL_CIRCLE * std::floor(o / FULL_CIRCLE)
                                          : NOT_A_NUMBER);
            e.sigmaOrientations.push_back(used ? sigmaOf(m_layout.set[s]) : NOT_A_NUMBER);
        }
        if (m_layout.scale >= 0) {
            e.scale      = m_state.scale;
            e.sigmaScale = sigmaOf(m_layout.scale);
        }
        test(all, vTPv);
    }

    void test(const std::vector<Linearised>& all, double vTPv)
    {
        const HorizontalEstimate& e = m_estimate;
        const std::array limits{noncentrality(m_settings.significance, m_settings.power, 1),
                                noncentrality(m_settings.significance, m_settings.power, 2)};
        std::vector<std::size_t>     used;
        std::vector<Eigen::MatrixXd> half;         // design * cofactor
        std::vector<Eigen::MatrixXd> whitening;    // of the weighted corrections, empty = untestable
        for (std::size_t i = 0; i < m_rows.size(); ++i) {
            const Row&            row = m_rows[i];
            PlanResidual&         r   = *row.result;
            const int             d   = row.dimension;
            const Eigen::MatrixXd hq  = all[i].design * m_cofactor;
            const Eigen::MatrixXd leverage = hq * all[i].design.transpose();
            const Eigen::MatrixXd one      = Eigen::MatrixXd::Identity(d, d);
            const Eigen::MatrixXd q        = r.used ? Eigen::MatrixXd(one - leverage)
                                                    : Eigen::MatrixXd(one + leverage);
            const Eigen::VectorXd v        = -all[i].misclosure.head(d);
            const auto toUnits = [&](const Eigen::MatrixXd& m) {
                const Eigen::MatrixXd c = row.factor * m * row.factor.transpose();
                Eigen::Vector2d       s = Eigen::Vector2d::Zero();
                s.head(d) = (e.varianceFactor * c.diagonal().cwiseMax(0.0)).cwiseSqrt();
                return s;
            };
            r.correction.head(d) = row.factor * v;
            r.sigmaCorrection    = toUnits(q);
            r.sigmaAdjusted      = toUnits(leverage);
            r.redundancy         = r.used ? std::clamp(q.trace() / d, 0.0, 1.0) : 1.0;
            r.statistic = r.pValue = r.detectable = r.influence = NOT_A_NUMBER;
            r.grossError.setConstant(NOT_A_NUMBER);
            used.push_back(i);
            half.push_back(hq);
            whitening.emplace_back();
            if (!r.used) {
                r.grossError         = -r.correction;
                continue;
            }
            const Eigen::SelfAdjointEigenSolver<Eigen::MatrixXd> eigen(q);
            if (!(eigen.eigenvalues()(0) > MIN_REDUNDANCY)) continue;
            const Eigen::MatrixXd& u = eigen.eigenvectors();
            whitening.back() = eigen.eigenvalues().cwiseSqrt().cwiseInverse().asDiagonal()
                               * u.transpose();
            r.statistic          = (whitening.back() * v).squaredNorm();
            r.grossError.head(d) = -row.factor * u
                                   * eigen.eigenvalues().cwiseInverse().asDiagonal()
                                   * u.transpose() * v;
            r.pValue     = correctionPValue(r.statistic, d, vTPv, e.dof, m_settings.scaleBySigma0);
            r.suspicious = r.pValue < m_settings.significance;

            // The direction in which an error is seen worst.
            const Eigen::VectorXd error =
                std::sqrt(e.varianceFactor * limits[static_cast<std::size_t>(d - 1)]
                          / eigen.eigenvalues()(0)) * u.col(0);
            r.detectable = (row.factor * error).norm();
            const Eigen::VectorXd shift = hq.transpose() * error;
            r.influence = 0.0;
            for (std::size_t p = 0; p < m_points.size(); ++p) {
                if (m_layout.point[p] < 0) continue;
                const double size = shift.segment<2>(m_layout.point[p]).norm();
                if (size > r.influence) { r.influence = size; r.influencePoint = p; }
            }
        }
        markGroups(used.size(), [&](std::size_t i) -> PlanResidual& { return *m_rows[i].result; },
                   [&](std::size_t i, std::size_t k) {
            if (whitening[i].size() == 0 || whitening[i].size() != whitening[k].size()) return false;
            const Eigen::MatrixXd c = whitening[i] * (half[i] * all[k].design.transpose())
                                      * whitening[k].transpose();
            return Eigen::JacobiSVD<Eigen::MatrixXd>(c).singularValues().minCoeff()
                   > 1.0 - SAME_CORRECTION;
        });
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

HorizontalEstimate adjustHorizontal(const std::vector<PlanPoint>&       points,
                                    const std::vector<PlanObservation>& observations,
                                    const HorizontalSettings&           settings)
{
    if (observations.empty()) throw DataException("The network has no measurements.");
    const std::vector<Eigen::Vector2d> start = approximatePositions(points, observations);
    std::vector<bool>                  used(observations.size(), true);
    std::vector<bool>                  knownUsed(points.size(), true);
    for (;;) {
        HorizontalEstimate e =
            Adjustment(points, observations, settings, used, knownUsed, start).run();
        if (!settings.removeOutliers) return e;
        // Only the worst value is left out: its error spoils the corrections of the others.
        const PlanResidual* worst = nullptr;
        std::size_t         place = 0;
        const auto consider = [&](const PlanResidual& r, std::size_t i) {
            if (!r.used || !r.suspicious) return;
            if (worst && !(r.pValue < worst->pValue
                           || (r.pValue == worst->pValue && r.statistic > worst->statistic))) return;
            worst = &r;
            place = i;
        };
        for (std::size_t i = 0; i < observations.size(); ++i) consider(e.observations[i], i);
        for (std::size_t p = 0; p < points.size(); ++p) {
            if (e.known[p]) consider(*e.known[p], observations.size() + p);
        }
        // The choice within a group would be a guess, and it changes the coordinates.
        if (!worst || worst->group != 0) return e;
        if (place < observations.size()) used[place] = false;
        else knownUsed[place - observations.size()] = false;
    }
}

} // namespace loki::geodesy
