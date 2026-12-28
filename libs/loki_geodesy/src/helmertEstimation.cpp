#include <loki/geodesy/helmertEstimation.hpp>

#include <loki/core/exceptions.hpp>
#include <loki/math/lsq.hpp>
#include <loki/stats/distributions.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <numeric>

using namespace loki;

namespace loki::geodesy {

namespace {

constexpr int    ROTATIONS       = 3;     // index of RX in the parameters
constexpr int    SCALE           = 6;     // index of the scale
constexpr int    MAX_ITERATIONS  = 100;
constexpr double CONVERGENCE     = 1.0e-13;   // change of the points, relative to the extent
constexpr double MIN_RCOND       = 1.0e-13;   // of the scaled normal matrix
constexpr double MIN_REDUNDANCY  = 1.0e-9;
constexpr int    START_STEPS     = 24;        // start angles of a rotation, 15 degrees apart
constexpr double NOT_A_NUMBER    = std::numeric_limits<double>::quiet_NaN();

using Block = Eigen::Matrix<double, 3, HELMERT_PARAMETERS>;
using Free  = std::array<bool, HELMERT_PARAMETERS>;

Eigen::Matrix3d axisRotation(int axis, double angle)
{
    return Eigen::AngleAxisd(angle, Eigen::Vector3d::Unit(axis)).toRotationMatrix();
}

Eigen::Matrix3d rotationMatrix(const Eigen::Vector3d& r)
{
    return axisRotation(2, r.z()) * axisRotation(1, r.y()) * axisRotation(0, r.x());
}

/// Derivative of the rotation about an axis by its angle.
Eigen::Matrix3d axisDerivative(int axis, double angle)
{
    const Eigen::Vector3d e = Eigen::Vector3d::Unit(axis);
    Eigen::Matrix3d       cross;
    cross << 0.0, -e.z(), e.y(), e.z(), 0.0, -e.x(), -e.y(), e.x(), 0.0;
    return cross * axisRotation(axis, angle);
}

/// Derivatives of (1 + scale) * R by RX, RY, RZ and the scale.
std::array<Eigen::Matrix3d, 4> matrixDerivatives(const Eigen::Vector3d& r, double scale)
{
    const Eigen::Matrix3d x = axisRotation(0, r.x());
    const Eigen::Matrix3d y = axisRotation(1, r.y());
    const Eigen::Matrix3d z = axisRotation(2, r.z());
    const double          m = 1.0 + scale;
    return {m * z * y * axisDerivative(0, r.x()), m * z * axisDerivative(1, r.y()) * x,
            m * axisDerivative(2, r.z()) * y * x, z * y * x};
}

/**
 * Coordinates of each equation are taken from a base point: the centroid where the shift is
 * estimated, the origin where it is not. Row i of `source` belongs to the target axis i.
 * With the centroid the shifts do not depend on the rotations and the scale, and no digits
 * are lost although the points may be 6000 km from the origin.
 */
struct Base {
    Eigen::Matrix3d source{Eigen::Matrix3d::Zero()};
    Eigen::Vector3d target{Eigen::Vector3d::Zero()};
};

/// Matrix times the point reduced to the base point of each equation.
Eigen::Vector3d reducedProduct(const Eigen::Matrix3d& matrix, const Eigen::Vector3d& point,
                               const Base& base)
{
    Eigen::Vector3d v;
    for (int i = 0; i < 3; ++i) v(i) = matrix.row(i).dot(point - base.source.row(i).transpose());
    return v;
}

/// Parameters during the estimation; shift is the target of the base point minus base.target.
struct State {
    Eigen::Vector3d shift{Eigen::Vector3d::Zero()};
    Eigen::Vector3d rotation{Eigen::Vector3d::Zero()};
    double          scale{0.0};
};

/// Derivatives of a transformed point by all parameters, zero columns for the fixed ones.
Block jacobian(const std::array<Eigen::Matrix3d, 4>& derivatives, const Eigen::Vector3d& point,
               const Base& base, const Free& estimated)
{
    Block j = Block::Zero();
    for (int k = 0; k < HELMERT_PARAMETERS; ++k) {
        if (!estimated[static_cast<std::size_t>(k)]) continue;
        if (k < ROTATIONS) j(k, k) = 1.0;
        else j.col(k) = reducedProduct(derivatives[static_cast<std::size_t>(k - ROTATIONS)],
                                       point, base);
    }
    return j;
}

Base basePoints(const std::vector<IdenticalPoint>& points, const std::vector<std::size_t>& used,
                const Free& estimated, Eigen::Vector3d& centroid)
{
    Eigen::Vector3d target = Eigen::Vector3d::Zero();
    centroid.setZero();
    for (const std::size_t i : used) {
        centroid += points[i].source;
        target   += points[i].target;
    }
    centroid /= static_cast<double>(used.size());
    target   /= static_cast<double>(used.size());
    Base base;
    for (int i = 0; i < 3; ++i) {
        if (!estimated[static_cast<std::size_t>(i)]) continue;
        base.source.row(i) = centroid.transpose();
        base.target(i)     = target(i);
    }
    return base;
}

/// Rotation and scale without weights: closed for three rotations, else the best start angles.
State startValues(const std::vector<IdenticalPoint>& points, const std::vector<std::size_t>& used,
                  const Free& estimated, const Base& base)
{
    // The rotation maximises the sum of R(i, j) * h(i, j).
    Eigen::Matrix3d h = Eigen::Matrix3d::Zero();
    for (const std::size_t p : used) {
        for (int i = 0; i < 3; ++i) {
            h.row(i) += (points[p].target(i) - base.target(i))
                        * (points[p].source.transpose() - base.source.row(i));
        }
    }
    State s;
    if (estimated[3] && estimated[4] && estimated[5]) {
        const Eigen::JacobiSVD<Eigen::Matrix3d> svd(h, Eigen::ComputeFullU | Eigen::ComputeFullV);
        Eigen::Vector3d sign = Eigen::Vector3d::Ones();
        if ((svd.matrixU() * svd.matrixV().transpose()).determinant() < 0.0) sign.z() = -1.0;
        const Eigen::Matrix3d r = svd.matrixU() * sign.asDiagonal() * svd.matrixV().transpose();
        s.rotation = {std::atan2(r(2, 1), r(2, 2)), std::asin(std::clamp(-r(2, 0), -1.0, 1.0)),
                      std::atan2(r(1, 0), r(0, 0))};
    } else {
        const auto steps = [&](int axis) {
            return estimated[static_cast<std::size_t>(ROTATIONS + axis)] ? START_STEPS : 1;
        };
        const double step = 2.0 * std::numbers::pi / START_STEPS;
        double       best = -std::numeric_limits<double>::infinity();
        for (int x = 0; x < steps(0); ++x) {
            for (int y = 0; y < steps(1); ++y) {
                for (int z = 0; z < steps(2); ++z) {
                    const Eigen::Vector3d r    = Eigen::Vector3d(x, y, z) * step;
                    const double          gain = rotationMatrix(r).cwiseProduct(h).sum();
                    if (gain <= best) continue;
                    best       = gain;
                    s.rotation = r;
                }
            }
        }
    }
    if (estimated[SCALE]) {
        const Eigen::Matrix3d r = rotationMatrix(s.rotation);
        double                size = 0.0;
        for (const std::size_t p : used) {
            size += reducedProduct(r, points[p].source, base).squaredNorm();
        }
        const double gain = r.cwiseProduct(h).sum();
        if (gain > 0.0 && size > 0.0) s.scale = gain / size - 1.0;
    }
    return s;
}

/// Linearised equations of one point multiplied by the inverse Cholesky factor of its covariance.
struct WeightedPoint {
    Block           design;
    Eigen::Vector3d misclosure;
    Eigen::Matrix3d factor;        // lower Cholesky factor of the covariance
};

Eigen::Matrix3d choleskyFactor(const Eigen::Matrix3d& covariance, const std::string& id)
{
    const Eigen::LLT<Eigen::Matrix3d> llt(covariance);
    const Eigen::Matrix3d             l = llt.matrixL();
    if (llt.info() != Eigen::Success || !(l.diagonal().minCoeff() > 0.0) || !l.allFinite()) {
        throw DataException("Point '" + id + "': the accuracy of its coordinates must not be zero "
                            "in both systems, and the covariance matrix must be valid.");
    }
    return l;
}

Eigen::Matrix3d misclosureCovariance(const IdenticalPoint& p, const Eigen::Matrix3d& matrix,
                                     bool knownAccuracy)
{
    if (!knownAccuracy) return Eigen::Matrix3d::Identity();
    const Eigen::Matrix3d q =
        p.targetCovariance + matrix * p.sourceCovariance * matrix.transpose();
    return 0.5 * (q + q.transpose());
}

/// The point is linearised at the adjusted source coordinates: this gives the exact minimum.
WeightedPoint weightedPoint(const IdenticalPoint& p, const State& s,
                            const std::array<Eigen::Matrix3d, 4>& derivatives, const Base& base,
                            const HelmertSettings& settings)
{
    WeightedPoint         w;
    const Eigen::Matrix3d m = (1.0 + s.scale) * rotationMatrix(s.rotation);
    w.misclosure = p.target - base.target - s.shift - reducedProduct(m, p.source, base);
    w.factor     = choleskyFactor(misclosureCovariance(p, m, settings.knownAccuracy), p.id);
    const auto l = w.factor.triangularView<Eigen::Lower>();

    Eigen::Vector3d adjusted = p.source;
    if (settings.knownAccuracy) {
        adjusted += p.sourceCovariance * m.transpose()
                    * w.factor.transpose().triangularView<Eigen::Upper>().solve(
                          l.solve(w.misclosure).eval());
    }
    w.design     = l.solve(jacobian(derivatives, adjusted, base, settings.estimated));
    w.misclosure = l.solve(w.misclosure).eval();
    return w;
}

/// Result of the adjustment of the used points.
struct Adjustment {
    State             state;
    HelmertCovariance cofactor{HelmertCovariance::Zero()};
    double            vTPv{0.0};
    int               iterations{0};
};

Adjustment adjust(const std::vector<IdenticalPoint>& points, const std::vector<std::size_t>& used,
                  const HelmertSettings& settings, const Base& base)
{
    std::vector<int> free;
    for (int k = 0; k < HELMERT_PARAMETERS; ++k) {
        if (settings.estimated[static_cast<std::size_t>(k)]) free.push_back(k);
    }
    const auto columns = static_cast<Eigen::Index>(free.size());
    const auto rows    = static_cast<Eigen::Index>(3 * used.size());

    double extent = 0.0;
    for (const std::size_t p : used) {
        extent = std::max(extent, (points[p].source.transpose().replicate<3, 1>()
                                   - base.source).cwiseAbs().maxCoeff());
    }

    Adjustment a;
    a.state = startValues(points, used, settings.estimated, base);
    for (a.iterations = 1; a.iterations <= MAX_ITERATIONS; ++a.iterations) {
        const auto      derivatives = matrixDerivatives(a.state.rotation, a.state.scale);
        Eigen::MatrixXd design(rows, columns);
        Eigen::VectorXd misclosure(rows);
        for (std::size_t i = 0; i < used.size(); ++i) {
            const WeightedPoint w =
                weightedPoint(points[used[i]], a.state, derivatives, base, settings);
            const auto row = static_cast<Eigen::Index>(3 * i);
            for (Eigen::Index k = 0; k < columns; ++k) {
                design.block<3, 1>(row, k) = w.design.col(free[static_cast<std::size_t>(k)]);
            }
            misclosure.segment<3>(row) = w.misclosure;
        }
        // Metres, radians and the scale have columns of very different size.
        const Eigen::RowVectorXd norms = design.colwise().norm();
        const auto undetermined = [] {
            return SingularMatrixException(
                "The identical points do not determine all the estimated parameters: three "
                "rotations need at least three points that are not on one line, and the rotation "
                "about Y must not be 90 degrees. Add points or estimate fewer parameters.");
        };
        if (!(norms.minCoeff() > 0.0)) throw undetermined();
        for (Eigen::Index k = 0; k < columns; ++k) design.col(k) /= norms(k);
        const Eigen::MatrixXd normal = design.transpose() * design;
        const Eigen::VectorXd eigen =
            Eigen::SelfAdjointEigenSolver<Eigen::MatrixXd>(normal, Eigen::EigenvaluesOnly)
                .eigenvalues();
        if (!(eigen(0) > MIN_RCOND * eigen(columns - 1))) throw undetermined();

        const LsqResult lsq  = LsqSolver::solve(design, misclosure);
        const Eigen::VectorXd step = lsq.coefficients.cwiseQuotient(norms.transpose());
        a.vTPv = lsq.vTPv;
        double change = 0.0;
        for (Eigen::Index k = 0; k < columns; ++k) {
            const int parameter = free[static_cast<std::size_t>(k)];
            if (parameter < ROTATIONS) a.state.shift(parameter) += step(k);
            else if (parameter < SCALE) a.state.rotation(parameter - ROTATIONS) += step(k);
            else a.state.scale += step(k);
            change = std::max(change, std::abs(step(k)) * (parameter < ROTATIONS ? 1.0 : extent));
            for (Eigen::Index m = 0; m < columns; ++m) {
                a.cofactor(parameter, free[static_cast<std::size_t>(m)]) =
                    lsq.cofactorX(k, m) / (norms(k) * norms(m));
            }
        }
        if (!std::isfinite(change) || !(a.state.scale > -1.0)) break;
        if (change <= CONVERGENCE * (1.0 + a.state.scale) * extent) return a;
    }
    throw ConvergenceException("The Helmert transformation did not converge. Check that both files "
                               "hold the same points with the same units and order of the axes.");
}

/// Angles in (-pi, pi].
Eigen::Vector3d wrapped(Eigen::Vector3d r)
{
    for (double& v : r) v = std::remainder(v, 2.0 * std::numbers::pi);
    return r;
}

/// Residuals and tests of all points, the used and the left out ones.
void testPoints(HelmertEstimate& e, const std::vector<IdenticalPoint>& points,
                const std::vector<bool>& isUsed, const Adjustment& a, const Base& base,
                const HelmertSettings& settings)
{
    const auto   derivatives = matrixDerivatives(a.state.rotation, a.state.scale);
    const double dof         = e.dof;
    e.points.resize(points.size());
    for (std::size_t i = 0; i < points.size(); ++i) {
        HelmertResidual&    r = e.points[i];
        const WeightedPoint w = weightedPoint(points[i], a.state, derivatives, base, settings);
        const double        sign = isUsed[i] ? -1.0 : 1.0;
        // Covariance of the weighted residual; for a used point it is its redundancy matrix.
        const Eigen::Matrix3d q = Eigen::Matrix3d::Identity()
                                  + sign * w.design * a.cofactor * w.design.transpose();
        r.used       = isUsed[i];
        r.residual   = w.factor * w.misclosure;
        r.covariance = e.varianceFactor * w.factor * q * w.factor.transpose();
        r.redundancy = isUsed[i] ? std::clamp(q.trace() / 3.0, 0.0, 1.0) : 1.0;
        r.pValue     = NOT_A_NUMBER;
        r.statistic  = NOT_A_NUMBER;

        const Eigen::SelfAdjointEigenSolver<Eigen::Matrix3d> eigen(q);
        if (!(eigen.eigenvalues()(0) > MIN_REDUNDANCY)) continue;
        const double t = (eigen.eigenvectors().transpose() * w.misclosure).array().square()
                             .cwiseQuotient(eigen.eigenvalues().array()).sum();
        r.statistic = t;
        if (!settings.scaleBySigma0) {
            r.pValue = 1.0 - stats::chi2Cdf(t, 3.0);
        } else {
            // The variance must come from the other points only.
            const double rest    = isUsed[i] ? a.vTPv - t : a.vTPv;
            const double restDof = isUsed[i] ? dof - 3.0 : dof;
            if (!(restDof > 0.0)) continue;
            // P(F(3, n) > x) = P(F(n, 3) < 1 / x), without a loss of digits for a small one.
            if (t > 0.0) r.pValue = rest > 0.0
                ? stats::fCdf((rest / restDof) / (t / 3.0), restDof, 3.0) : 0.0;
            else r.pValue = 1.0;
        }
        r.suspicious = r.pValue < settings.significance;
    }
}

} // namespace

// -----------------------------------------------------------------------------
//  SimilarityTransform, HelmertEstimate
// -----------------------------------------------------------------------------

Eigen::Matrix3d SimilarityTransform::matrix() const
{
    return (1.0 + scale) * rotationMatrix(rotation);
}

Eigen::Vector3d SimilarityTransform::apply(const Eigen::Vector3d& source) const
{
    return translation + matrix() * source;
}

Eigen::Matrix3d HelmertEstimate::transformedCovariance(
    const Eigen::Vector3d& source, const Eigen::Matrix3d& sourceCovariance) const
{
    Base base;
    base.source = m_basePoints;
    Free all;
    all.fill(true);      // the fixed parameters have zero covariance
    const Block j =
        jacobian(matrixDerivatives(transform.rotation, transform.scale), source, base, all);
    const Eigen::Matrix3d m = transform.matrix();
    return m * sourceCovariance * m.transpose() + j * m_reducedCovariance * j.transpose();
}

// -----------------------------------------------------------------------------
//  Estimation
// -----------------------------------------------------------------------------

HelmertEstimate estimateHelmert(const std::vector<IdenticalPoint>& points,
                                const HelmertSettings&             input)
{
    HelmertSettings settings = input;
    if (!settings.knownAccuracy) settings.scaleBySigma0 = true;   // nothing else is known
    const auto parameters = static_cast<int>(
        std::count(settings.estimated.begin(), settings.estimated.end(), true));
    if (parameters == 0) throw ConfigException("At least one parameter must be estimated.");

    std::vector<bool>        isUsed(points.size(), true);
    std::vector<std::size_t> used(points.size());
    std::iota(used.begin(), used.end(), std::size_t{0});

    for (;;) {
        HelmertEstimate e;
        e.dof = 3 * static_cast<int>(used.size()) - parameters;
        if (e.dof < 0 || used.empty() || (e.dof == 0 && !settings.knownAccuracy)) {
            throw DataException(std::to_string(used.size()) + " identical points are not enough for "
                                + std::to_string(parameters) + " parameters"
                                + (e.dof == 0 ? " and their accuracy." : "."));
        }
        const Base       base = basePoints(points, used, settings.estimated, e.centroid);
        const Adjustment a    = adjust(points, used, settings, base);

        e.iterations   = a.iterations;
        e.sigma0       = e.dof > 0 ? std::sqrt(a.vTPv / e.dof) : NOT_A_NUMBER;
        e.globalPValue = NOT_A_NUMBER;
        if (e.dof > 0 && settings.knownAccuracy) {
            const double lower = stats::chi2Cdf(a.vTPv, e.dof);
            e.globalPValue     = 2.0 * std::min(lower, 1.0 - lower);
        }
        if (settings.scaleBySigma0 && e.dof > 0) e.varianceFactor = e.sigma0 * e.sigma0;

        // Shifts at the origin from those at the base points.
        const Eigen::Matrix3d m = (1.0 + a.state.scale) * rotationMatrix(a.state.rotation);
        const auto derivatives  = matrixDerivatives(a.state.rotation, a.state.scale);
        HelmertCovariance toOrigin = HelmertCovariance::Identity();
        for (int i = 0; i < 3; ++i) {
            const Eigen::Vector3d b = base.source.row(i).transpose();
            e.transform.translation(i) = base.target(i) + a.state.shift(i) - m.row(i).dot(b);
            for (int k = 0; k < 4; ++k) {
                toOrigin(i, ROTATIONS + k) =
                    -derivatives[static_cast<std::size_t>(k)].row(i).dot(b);
            }
        }
        e.transform.rotation  = wrapped(a.state.rotation);
        e.transform.scale     = a.state.scale;
        e.m_reducedCovariance = e.varianceFactor * a.cofactor;
        e.m_basePoints        = base.source;
        e.covariance          = toOrigin * e.m_reducedCovariance * toOrigin.transpose();
        e.centroidShift       = base.target + a.state.shift + reducedProduct(m, e.centroid, base)
                                - e.centroid;
        e.centroidCovariance  = e.transformedCovariance(e.centroid, Eigen::Matrix3d::Zero());
        testPoints(e, points, isUsed, a, base, settings);
        if (!settings.removeOutliers) return e;

        // Only the worst point is left out: its error spoils the residuals of the others.
        std::size_t worst = points.size();
        for (const std::size_t i : used) {
            if (e.points[i].suspicious
                && (worst == points.size() || e.points[i].statistic > e.points[worst].statistic)) {
                worst = i;
            }
        }
        if (worst == points.size() || e.dof <= 3) return e;
        isUsed[worst] = false;
        std::erase(used, worst);
    }
}

} // namespace loki::geodesy
