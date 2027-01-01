#pragma once

#include "networkTests.hpp"

#include <loki/core/exceptions.hpp>
#include <loki/geodesy/networkEstimate.hpp>
#include <loki/stats/distributions.hpp>

#include <Eigen/Dense>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <numbers>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

/**
 * @file networkCore.hpp
 * @brief Least-squares adjustment shared by the networks in a plane and in space (internal).
 */
namespace loki::geodesy {

inline constexpr double NOT_A_NUMBER = std::numeric_limits<double>::quiet_NaN();
inline constexpr double FULL_CIRCLE  = 2.0 * std::numbers::pi;

inline Eigen::Index idx(std::size_t i) { return static_cast<Eigen::Index>(i); }

/// Angle in [-pi, pi].
inline double wrap(double angle) { return std::remainder(angle, FULL_CIRCLE); }

/// Lower Cholesky factor of the covariance of one measurement.
inline Eigen::MatrixXd factorOf(const Eigen::MatrixXd& covariance, const std::string& name)
{
    const Eigen::LLT<Eigen::MatrixXd> llt(covariance);
    const Eigen::MatrixXd             l = llt.matrixL();
    if (llt.info() != Eigen::Success || !l.allFinite() || !(l.diagonal().minCoeff() > 0.0)) {
        throw DataException(name + ": the accuracy must be positive.");
    }
    return l;
}

/**
 * @brief Gauss-Newton iterations, free network, accuracy and tests of the measurements.
 *
 * The derived class adds the points, the measurements and the other unknowns in its constructor
 * and linearises the rows.
 *
 * @tparam Estimate NetworkEstimate or a structure derived from it.
 */
template <typename Estimate>
class NetworkCore {
public:
    static constexpr int D = Estimate::DIMENSION;
    using Vector   = typename Estimate::Vector;
    using Residual = typename Estimate::Residual;

    virtual ~NetworkCore() = default;
    // The rows point into the estimate.
    NetworkCore(const NetworkCore&)            = delete;
    NetworkCore& operator=(const NetworkCore&) = delete;

    /// Iterates to the solution. The object cannot be used after it.
    Estimate run()
    {
        for (int i = 1; i <= MAX_ITERATIONS; ++i) {
            const double change   = iterate();
            m_estimate.iterations = i;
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

    /// Values of the measurements that fit the starting coordinates: computed minus given value.
    [[nodiscard]] std::vector<Vector> expectedChanges() const
    {
        std::vector<Vector> out(m_estimate.observations.size(), Vector::Zero());
        for (const Row& r : m_rows) {
            if (!r.isKnown) out[r.source].head(r.dimension) = -linearise(r).misclosure;
        }
        return out;
    }

protected:
    /// Rows of one measurement or of one known point.
    struct Row {
        std::size_t     source;         ///< Index of the measurement or of the point.
        bool            isKnown;
        int             dimension;
        Eigen::MatrixXd factor;         ///< Lower Cholesky factor of the covariance.
        Residual*       result;
    };

    /// Measured minus computed value and derivatives of the computed one.
    struct Linearised {
        Eigen::VectorXd misclosure;
        Eigen::MatrixXd design;
    };

    const NetworkSettings& m_settings;
    Estimate               m_estimate;

    NetworkCore(const NetworkSettings& settings, const std::vector<Vector>& start,
                std::size_t observations)
        : m_settings(settings), m_positions(start)
    {
        m_estimate.approximate = start;
        m_estimate.observations.resize(observations);
        m_estimate.known.resize(start.size());
    }

    // ---- set-up, in this order: points, other unknowns, finishLayout() --------------------------

    void addPoint(const std::string& id, bool fixed)
    {
        m_ids.push_back(id);
        m_point.push_back(fixed && !m_settings.free ? -1 : m_coordinates);
        if (m_point.back() >= 0) m_coordinates += D;
        m_count = m_coordinates;
    }
    void addObservation(std::size_t i, bool used, Eigen::MatrixXd factor)
    {
        addRow(i, false, used, std::move(factor), m_estimate.observations[i]);
    }
    void addKnown(std::size_t point, bool used, Eigen::MatrixXd factor)
    {
        addRow(point, true, used, std::move(factor), m_estimate.known[point].emplace());
    }
    /// One reading of a set gives an approximate orientation; they are averaged.
    void addOrientation(std::size_t set, double orientation)
    {
        if (set >= m_set.size()) {
            m_set.resize(set + 1, -1);
            m_orientationSum.resize(set + 1, Eigen::Vector2d::Zero());
        }
        if (m_set[set] < 0) m_set[set] = m_count++;
        m_orientationSum[set] += Eigen::Vector2d(std::cos(orientation), std::sin(orientation));
    }
    /// Column of another unknown, call it after addOrientation().
    [[nodiscard]] Eigen::Index addUnknown() { return m_count++; }

    void finishLayout(bool hasDistances)
    {
        if (m_settings.estimateScale) {
            if (!hasDistances) throw DataException("The scale of distances needs measured distances.");
            m_scale = addUnknown();
        }
        if (m_coordinates == 0) {
            throw DataException("All points are fixed, there is nothing to compute.");
        }
        m_estimate.unknowns = static_cast<std::size_t>(m_count);
        m_others            = Eigen::VectorXd::Zero(m_count - m_coordinates);
        for (std::size_t s = 0; s < m_set.size(); ++s) {
            if (m_set[s] >= 0) {
                m_others(m_set[s] - m_coordinates) =
                    std::atan2(m_orientationSum[s].y(), m_orientationSum[s].x());
            }
        }
    }

    // ---- access for the linearisation ---------------------------------------------------------

    [[nodiscard]] const Vector& position(std::size_t p) const { return m_positions[p]; }
    [[nodiscard]] Eigen::Index  column(std::size_t p) const { return m_point[p]; }   ///< -1 = fixed.
    [[nodiscard]] Eigen::Index  unknowns() const { return m_count; }
    [[nodiscard]] double        value(Eigen::Index c) const { return m_others(c - m_coordinates); }
    void                        setValue(Eigen::Index c, double v) { m_others(c - m_coordinates) = v; }
    [[nodiscard]] double        scale() const { return m_scale >= 0 ? value(m_scale) : 0.0; }
    [[nodiscard]] double        sigmaOf(Eigen::Index c) const
    {
        return std::sqrt(m_estimate.varianceFactor * std::max(0.0, m_cofactor(c, c)));
    }
    /// NaN for a set without a used reading.
    [[nodiscard]] double orientation(std::size_t set) const
    {
        return set < m_set.size() && m_set[set] >= 0 ? value(m_set[set]) : NOT_A_NUMBER;
    }

    [[nodiscard]] Linearised emptyRow(const Row& r) const
    {
        return {Eigen::VectorXd::Zero(r.dimension), Eigen::MatrixXd::Zero(r.dimension, m_count)};
    }
    /// Adds the derivative of a value that depends on the difference of the points b - a.
    void addDerivative(Eigen::MatrixXd& design, int row, std::size_t a, std::size_t b,
                       const Eigen::Matrix<double, 1, D>& byTarget) const
    {
        if (m_point[b] >= 0) design.template block<1, D>(row, m_point[b]) += byTarget;
        if (m_point[a] >= 0) design.template block<1, D>(row, m_point[a]) -= byTarget;
    }
    /// Adds the derivative by the coordinates of one point.
    void addPointDerivative(Eigen::MatrixXd& design, int row, std::size_t p,
                            const Eigen::Matrix<double, 1, D>& byPoint) const
    {
        if (m_point[p] >= 0) design.template block<1, D>(row, m_point[p]) += byPoint;
    }
    void addOrientationDerivative(Linearised& l, std::size_t set) const
    {
        if (set < m_set.size() && m_set[set] >= 0) l.design(0, m_set[set]) = -1.0;
    }
    void addScale(Linearised& l, double distance) const
    {
        if (m_scale >= 0) l.design(0, m_scale) = distance;
    }
    /// A clockwise rotation of the network in the column `generator` turns the orientations.
    void turnOrientations(Eigen::MatrixXd& generators, Eigen::Index generator) const
    {
        for (const Eigen::Index c : m_set) {
            if (c >= 0) generators(c, generator) = 1.0;
        }
    }
    /// A larger network in the column `generator` needs a smaller scale of the distances.
    void scaleDistances(Eigen::MatrixXd& generators, Eigen::Index generator) const
    {
        if (m_scale >= 0) generators(m_scale, generator) = -(1.0 + scale());
    }

    // ---- the network --------------------------------------------------------------------------

    [[nodiscard]] virtual Linearised linearise(const Row& r) const = 0;

    /**
     * Shifts, rotations and scale of the whole network as changes of the unknowns. Those that no
     * measurement sees are found numerically, so the derivatives must not see them at all.
     */
    [[nodiscard]] virtual Eigen::MatrixXd generators(const std::vector<Vector>& positions) const = 0;

    /// Copies the other unknowns to the estimate.
    virtual void finishOthers(Estimate& /*estimate*/) const {}

    /// What a network that cannot be computed needs.
    [[nodiscard]] virtual std::string advice() const = 0;

private:
    static constexpr double CONVERGENCE_M   = 1.0e-7;
    static constexpr int    MAX_ITERATIONS  = 50;
    static constexpr double MIN_RCOND       = 1.0e-13;  // of the scaled normal matrix
    static constexpr double NULL_NORM       = 1.0e-16;  // squared effect of a free shift, rotation, scale
    static constexpr double SAME_CORRECTION = 1.0e-6;   // 1 - correlation of inseparable values

    std::vector<std::string>     m_ids;
    std::vector<Vector>          m_positions;
    Eigen::VectorXd              m_others;              // the unknowns that are not coordinates
    std::vector<Row>             m_rows;
    std::vector<Eigen::Index>    m_point;               // first column of a point, -1 = fixed
    std::vector<Eigen::Index>    m_set;                 // -1 = set without used readings
    std::vector<Eigen::Vector2d> m_orientationSum;
    Eigen::Index                 m_scale{-1};
    Eigen::Index                 m_coordinates{0};
    Eigen::Index                 m_count{0};
    Eigen::MatrixXd              m_cofactor;            // of the unknowns

    void addRow(std::size_t source, bool isKnown, bool used, Eigen::MatrixXd factor, Residual& r)
    {
        r.used      = used;
        r.dimension = static_cast<int>(factor.rows());
        m_rows.push_back({source, isKnown, r.dimension, std::move(factor), &r});
    }

    /// Rows divided by their accuracy.
    [[nodiscard]] Linearised weighted(const Row& r) const
    {
        Linearised l   = linearise(r);
        const auto low = r.factor.template triangularView<Eigen::Lower>();
        l.design       = low.solve(l.design).eval();
        l.misclosure   = low.solve(l.misclosure).eval();
        return l;
    }

    /// Name of the point that the weakest combination of the unknowns moves most.
    [[nodiscard]] std::string weakestPoint(const Eigen::VectorXd& change) const
    {
        double      largest = -1.0;
        std::size_t point   = 0;
        for (std::size_t p = 0; p < m_ids.size(); ++p) {
            if (m_point[p] < 0) continue;
            const double size = change.template segment<D>(m_point[p]).norm();
            if (size > largest) { largest = size; point = p; }
        }
        return m_ids[point];
    }

    /// One Gauss-Newton step; returns the largest change of a coordinate [m].
    double iterate()
    {
        Eigen::Index rows = 0;
        for (const Row& r : m_rows) rows += r.result->used ? r.dimension : 0;
        Eigen::MatrixXd design(rows, m_count);
        Eigen::VectorXd misclosure(rows);
        Eigen::Index at = 0;
        for (const Row& r : m_rows) {
            if (!r.result->used) continue;
            const Linearised l = weighted(r);
            design.middleRows(at, r.dimension)  = l.design;
            misclosure.segment(at, r.dimension) = l.misclosure;
            at += r.dimension;
        }

        // Metres, radians and the scale have columns of very different size.
        const Eigen::VectorXd norms = design.colwise().norm().transpose();
        for (std::size_t p = 0; p < m_ids.size(); ++p) {
            const Eigen::Index c = m_point[p];
            if (c >= 0 && !(norms.template segment<D>(c).norm() > 0.0)) throw undetermined(m_ids[p]);
        }
        const double          floor = norms.maxCoeff() * 1.0e-12;
        const Eigen::VectorXd size  = norms.cwiseMax(floor);
        const Eigen::MatrixXd a     = design * size.cwiseInverse().asDiagonal();
        Eigen::MatrixXd       normal = a.transpose() * a;
        Eigen::VectorXd       right  = a.transpose() * misclosure;
        Eigen::MatrixXd       freedom;         // changes that no measurement sees
        Eigen::MatrixXd       datum;           // their part that must stay zero
        if (m_settings.free) {
            const Eigen::MatrixXd current = size.asDiagonal() * generators(m_positions);
            const Eigen::VectorXd scaleOf = current.colwise().norm().cwiseInverse().transpose();
            const Eigen::MatrixXd unit    = current * scaleOf.asDiagonal();
            const Eigen::MatrixXd seen    = a * unit;
            const Eigen::SelfAdjointEigenSolver<Eigen::MatrixXd> eigen(seen.transpose() * seen);
            int defect = 0;
            while (defect < current.cols()
                   && eigen.eigenvalues()(defect) < NULL_NORM * static_cast<double>(rows)) {
                ++defect;
            }
            m_estimate.defect = defect;
            const Eigen::MatrixXd mix = eigen.eigenvectors().leftCols(defect);
            freedom = unit * mix;
            // The nearest solution to the approximate coordinates.
            Eigen::MatrixXd start = generators(m_estimate.approximate);
            start.bottomRows(m_count - m_coordinates).setZero();
            datum = size.cwiseInverse().asDiagonal() * start * scaleOf.asDiagonal() * mix;
            const Eigen::VectorXd length = datum.colwise().norm().transpose();
            datum = (datum * length.cwiseInverse().asDiagonal()).eval();
            Eigen::VectorXd back = Eigen::VectorXd::Zero(m_count);
            for (std::size_t p = 0; p < m_ids.size(); ++p) {
                back.template segment<D>(m_point[p]) =
                    m_estimate.approximate[p] - m_positions[p];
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
        for (std::size_t p = 0; p < m_ids.size(); ++p) {
            if (m_point[p] < 0) continue;
            const Vector d = step.template segment<D>(m_point[p]);
            m_positions[p] += d;
            change = std::max(change, d.cwiseAbs().maxCoeff());
        }
        m_others += step.tail(m_count - m_coordinates);
        return change;
    }

    [[nodiscard]] DataException undetermined(const std::string& point) const
    {
        return DataException("The measurements do not determine the network, see point '" + point
                             + "'. " + advice());
    }

    void finish()
    {
        Estimate& e = m_estimate;
        e.positions = m_positions;

        std::vector<Linearised> all;
        double                  vTPv = 0.0;
        int                     count = 0;
        for (const Row& r : m_rows) {
            all.push_back(weighted(r));
            if (!r.result->used) continue;
            vTPv += all.back().misclosure.squaredNorm();
            count += r.dimension;
        }
        e.dof          = count - static_cast<int>(m_count) + e.defect;
        e.sigma0       = e.dof > 0 ? std::sqrt(vTPv / e.dof) : NOT_A_NUMBER;
        e.globalPValue = NOT_A_NUMBER;
        if (e.dof > 0) {
            const double lower = stats::chi2Cdf(vTPv, e.dof);
            e.globalPValue     = 2.0 * std::min(lower, 1.0 - lower);
            if (m_settings.scaleBySigma0) e.varianceFactor = e.sigma0 * e.sigma0;
        }

        const std::size_t n = m_ids.size();
        e.covariance        = Eigen::MatrixXd::Zero(idx(D * n), idx(D * n));
        for (std::size_t p = 0; p < n; ++p) {
            for (std::size_t q = 0; q < n; ++q) {
                if (m_point[p] < 0 || m_point[q] < 0) continue;
                e.covariance.template block<D, D>(idx(D * p), idx(D * q)) =
                    e.varianceFactor
                    * m_cofactor.template block<D, D>(m_point[p], m_point[q]);
            }
        }
        for (std::size_t s = 0; s < m_set.size(); ++s) {
            const double o = orientation(s);
            e.orientations.push_back(o - FULL_CIRCLE * std::floor(o / FULL_CIRCLE));
            e.sigmaOrientations.push_back(m_set[s] >= 0 ? sigmaOf(m_set[s]) : NOT_A_NUMBER);
        }
        if (m_scale >= 0) {
            e.scale      = scale();
            e.sigmaScale = sigmaOf(m_scale);
        }
        finishOthers(e);
        test(all, vTPv);
    }

    void test(const std::vector<Linearised>& all, double vTPv)
    {
        const Estimate& e = m_estimate;
        std::array<double, static_cast<std::size_t>(D)> limits{};
        for (int k = 1; k <= D; ++k) {
            limits[static_cast<std::size_t>(k - 1)] =
                noncentrality(m_settings.significance, m_settings.power, k);
        }
        std::vector<Eigen::MatrixXd> half;         // design * cofactor
        std::vector<Eigen::MatrixXd> whitening;    // of the weighted corrections, empty = untestable
        for (std::size_t i = 0; i < m_rows.size(); ++i) {
            const Row&            row = m_rows[i];
            Residual&             r   = *row.result;
            const int             d   = row.dimension;
            const Eigen::MatrixXd hq  = all[i].design * m_cofactor;
            const Eigen::MatrixXd leverage = hq * all[i].design.transpose();
            const Eigen::MatrixXd one      = Eigen::MatrixXd::Identity(d, d);
            const Eigen::MatrixXd q        = r.used ? Eigen::MatrixXd(one - leverage)
                                                    : Eigen::MatrixXd(one + leverage);
            const Eigen::VectorXd v        = -all[i].misclosure;
            const auto toUnits = [&](const Eigen::MatrixXd& m) {
                const Eigen::MatrixXd c = row.factor * m * row.factor.transpose();
                Vector                s = Vector::Zero();
                s.head(d) = (e.varianceFactor * c.diagonal().cwiseMax(0.0)).cwiseSqrt();
                return s;
            };
            r.correction.head(d) = row.factor * v;
            r.sigmaCorrection    = toUnits(q);
            r.sigmaAdjusted      = toUnits(leverage);
            r.redundancy         = r.used ? std::clamp(q.trace() / d, 0.0, 1.0) : 1.0;
            r.statistic = r.pValue = r.detectable = r.influence = NOT_A_NUMBER;
            r.grossError.setConstant(NOT_A_NUMBER);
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
            for (std::size_t p = 0; p < m_ids.size(); ++p) {
                if (m_point[p] < 0) continue;
                const double size = shift.template segment<D>(m_point[p]).norm();
                if (size > r.influence) { r.influence = size; r.influencePoint = p; }
            }
        }
        markGroups(m_rows.size(), [&](std::size_t i) -> Residual& { return *m_rows[i].result; },
                   [&](std::size_t i, std::size_t k) {
            if (whitening[i].size() == 0 || whitening[i].size() != whitening[k].size()) return false;
            const Eigen::MatrixXd c = whitening[i] * (half[i] * all[k].design.transpose())
                                      * whitening[k].transpose();
            return Eigen::JacobiSVD<Eigen::MatrixXd>(c).singularValues().minCoeff()
                   > 1.0 - SAME_CORRECTION;
        });
    }
};

/**
 * @brief Replaces the values of planned measurements by those that fit the coordinates.
 *
 * Angles are in [0, 2 pi), the first reading of every set of directions is zero.
 *
 * @param changes    Of NetworkCore::expectedChanges().
 * @param isTurn     isTurn(o) is true for a direction, angle or azimuth.
 * @param isReading  isReading(o) is true for a direction.
 */
template <typename Observation, typename Vector, typename IsTurn, typename IsReading>
void setExpectedValues(std::vector<Observation>& observations, const std::vector<Vector>& changes,
                       IsTurn isTurn, IsReading isReading)
{
    constexpr double                        ROUNDING = 1.0e-12;     // zero must not become 2 pi
    std::unordered_map<std::size_t, double> zero;
    for (std::size_t i = 0; i < observations.size(); ++i) {
        Observation& o = observations[i];
        o.value += changes[i];
        if (!isTurn(o)) continue;
        if (isReading(o)) o.value.x() -= zero.emplace(o.set, o.value.x()).first->second;
        o.value.x() -= FULL_CIRCLE * std::floor((o.value.x() + ROUNDING) / FULL_CIRCLE);
    }
}

/**
 * @brief Repeats the adjustment without the worst suspicious value until none is left.
 *
 * @param solve solve(used, knownUsed) adjusts the network with the marked measurements and
 *              known points.
 */
template <typename Estimate, typename Solve>
Estimate adjustWithoutOutliers(std::size_t observations, std::size_t points, bool remove, Solve solve)
{
    std::vector<bool> used(observations, true);
    std::vector<bool> knownUsed(points, true);
    for (;;) {
        Estimate e = solve(used, knownUsed);
        if (!remove) return e;
        // Only the worst value is left out: its error spoils the corrections of the others.
        const typename Estimate::Residual* worst = nullptr;
        std::size_t         place = 0;
        const auto consider = [&](const typename Estimate::Residual& r, std::size_t i) {
            if (!r.used || !r.suspicious) return;
            if (worst && !(r.pValue < worst->pValue
                           || (r.pValue == worst->pValue && r.statistic > worst->statistic))) return;
            worst = &r;
            place = i;
        };
        for (std::size_t i = 0; i < observations; ++i) consider(e.observations[i], i);
        for (std::size_t p = 0; p < points; ++p) {
            if (e.known[p]) consider(*e.known[p], observations + p);
        }
        // The choice within a group would be a guess, and it changes the coordinates.
        if (!worst || worst->group != 0) return e;
        if (place < observations) used[place] = false;
        else knownUsed[place - observations] = false;
    }
}

} // namespace loki::geodesy
