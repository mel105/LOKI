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

constexpr int    MAX_ITERATIONS  = 100;
constexpr double CONVERGENCE     = 1.0e-13;   // change of the points, relative to the extent
constexpr double MIN_RCOND       = 1.0e-13;   // of the scaled normal matrix
constexpr double MIN_REDUNDANCY  = 1.0e-9;
constexpr double MIRROR_RATIO    = 1.0e-2;    // sum of squares with and without a reflection
constexpr double MIN_MISFIT      = 1.0e-6;    // squared, relative to the size of the network
constexpr int    START_STEPS     = 24;        // start angles of a rotation, 15 degrees apart
constexpr double NOT_A_NUMBER    = std::numeric_limits<double>::quiet_NaN();

/// Derivatives of a transformed point by the parameters, one row for each coordinate.
using Block = Eigen::Matrix<double, Eigen::Dynamic, Eigen::Dynamic, 0, 3, 7>;

/// Parameters of the matrix, i.e. all but the shifts, in the order of parameterNames().
using MatrixParameters = Eigen::Matrix<double, Eigen::Dynamic, 1, 0, 4, 1>;

Eigen::Matrix3d axisRotation(int axis, double angle)
{
    return Eigen::AngleAxisd(angle, Eigen::Vector3d::Unit(axis)).toRotationMatrix();
}

/// Derivative of the rotation about an axis by its angle.
Eigen::Matrix3d axisDerivative(int axis, double angle)
{
    const Eigen::Vector3d e = Eigen::Vector3d::Unit(axis);
    Eigen::Matrix3d       cross;
    cross << 0.0, -e.z(), e.y(), e.z(), 0.0, -e.x(), -e.y(), e.x(), 0.0;
    return cross * axisRotation(axis, angle);
}

Eigen::Matrix3d rotation3d(double rx, double ry, double rz)
{
    return axisRotation(2, rz) * axisRotation(1, ry) * axisRotation(0, rx);
}

Eigen::Matrix2d rotation2d(double r)
{
    Eigen::Matrix2d m;
    m << std::cos(r), -std::sin(r), std::sin(r), std::cos(r);
    return m;
}

/// Number of matrix parameters that are angles; the scale follows them.
int angleCount(TransformModel model) noexcept
{
    switch (model) {
        case TransformModel::SIMILARITY_3D: return 3;
        case TransformModel::CONGRUENT_2D:
        case TransformModel::SIMILARITY_2D: return 1;
        case TransformModel::AFFINE_2D:     break;
    }
    return 0;
}

CoordMatrix matrixOf(TransformModel model, const MatrixParameters& p)
{
    switch (model) {
        case TransformModel::SIMILARITY_3D: return (1.0 + p(3)) * rotation3d(p(0), p(1), p(2));
        case TransformModel::CONGRUENT_2D:  return rotation2d(p(0));
        case TransformModel::SIMILARITY_2D: return (1.0 + p(1)) * rotation2d(p(0));
        case TransformModel::AFFINE_2D:     break;
    }
    Eigen::Matrix2d m;
    m << p(0), p(1), p(2), p(3);
    return m;
}

/// Derivatives of matrixOf() by its parameters.
std::vector<CoordMatrix> matrixDerivatives(TransformModel model, const MatrixParameters& p)
{
    if (model == TransformModel::SIMILARITY_3D) {
        const Eigen::Matrix3d x = axisRotation(0, p(0));
        const Eigen::Matrix3d y = axisRotation(1, p(1));
        const Eigen::Matrix3d z = axisRotation(2, p(2));
        const double          m = 1.0 + p(3);
        return {m * z * y * axisDerivative(0, p(0)), m * z * axisDerivative(1, p(1)) * x,
                m * axisDerivative(2, p(2)) * y * x, z * y * x};
    }
    std::vector<CoordMatrix> d;
    if (model == TransformModel::AFFINE_2D) {
        for (int k = 0; k < 4; ++k) {
            CoordMatrix e = CoordMatrix::Zero(2, 2);
            e(k / 2, k % 2) = 1.0;
            d.push_back(e);
        }
        return d;
    }
    const bool   scaled = model == TransformModel::SIMILARITY_2D;
    const double m      = scaled ? 1.0 + p(1) : 1.0;
    // The derivative of a rotation is the rotation by a right angle more.
    d.emplace_back(m * rotation2d(p(0) + 0.5 * std::numbers::pi));
    if (scaled) d.emplace_back(rotation2d(p(0)));
    return d;
}

/**
 * Coordinates of each equation are taken from a base point: the centroid where the shift is
 * estimated, the origin where it is not. Row i of `source` belongs to the target axis i.
 * With the centroid the shifts do not depend on the matrix, and no digits are lost although
 * the points may be 6000 km from the origin.
 */
struct Base {
    CoordMatrix source;
    CoordVector target;
};

/// Matrix times the point reduced to the base point of each equation.
CoordVector reducedProduct(const CoordMatrix& matrix, const CoordVector& point, const Base& base)
{
    CoordVector v(point.size());
    for (Eigen::Index i = 0; i < v.size(); ++i) {
        v(i) = matrix.row(i).dot(point - CoordVector(base.source.row(i).transpose()));
    }
    return v;
}

/// Parameters during the estimation; shift is the target of the base point minus base.target.
struct State {
    CoordVector      shift;
    MatrixParameters matrix;
};

/// The problem without its points: which columns belong to which parameters.
struct Setup {
    HelmertSettings   settings;
    Eigen::Index      dim{3};
    std::vector<bool> estimated;    // all parameters of the model

    [[nodiscard]] Eigen::Index count() const
    { return static_cast<Eigen::Index>(estimated.size()); }
};

Block jacobian(const std::vector<CoordMatrix>& derivatives, const CoordVector& point,
               const Base& base, const std::vector<bool>& estimated)
{
    const Eigen::Index dim = point.size();
    Block              j   = Block::Zero(dim, static_cast<Eigen::Index>(estimated.size()));
    for (Eigen::Index k = 0; k < j.cols(); ++k) {
        if (!estimated[static_cast<std::size_t>(k)]) continue;
        if (k < dim) j(k, k) = 1.0;
        else j.col(k) = reducedProduct(derivatives[static_cast<std::size_t>(k - dim)], point, base);
    }
    return j;
}

Base basePoints(const std::vector<IdenticalPoint>& points, const std::vector<std::size_t>& used,
                const Setup& setup, CoordVector& centroid)
{
    CoordVector target = CoordVector::Zero(setup.dim);
    centroid           = CoordVector::Zero(setup.dim);
    for (const std::size_t i : used) {
        centroid += points[i].source;
        target   += points[i].target;
    }
    centroid /= static_cast<double>(used.size());
    target   /= static_cast<double>(used.size());
    Base base{CoordMatrix::Zero(setup.dim, setup.dim), CoordVector::Zero(setup.dim)};
    for (Eigen::Index i = 0; i < setup.dim; ++i) {
        if (!setup.estimated[static_cast<std::size_t>(i)]) continue;
        base.source.row(i) = centroid.transpose();
        base.target(i)     = target(i);
    }
    return base;
}

SingularMatrixException undetermined()
{
    return SingularMatrixException(
        "The identical points do not determine all the estimated parameters. Three rotations "
        "and the affine transformation need at least three points that are not on one line; "
        "the rotation about Y must not be 90 degrees. Add points or use a simpler model.");
}

/// Sums of products of the reduced coordinates.
struct Moments {
    CoordMatrix cross;     // target times source
    CoordMatrix source;    // source times source, only for equal base points in all equations
    double      target{0.0};
};

Moments momentsOf(const std::vector<IdenticalPoint>& points, const std::vector<std::size_t>& used,
                  const Setup& setup, const Base& base)
{
    Moments m{CoordMatrix::Zero(setup.dim, setup.dim), CoordMatrix::Zero(setup.dim, setup.dim)};
    for (const std::size_t p : used) {
        const CoordVector y = points[p].target - base.target;
        for (Eigen::Index i = 0; i < setup.dim; ++i) {
            m.cross.row(i) += y(i) * (points[p].source.transpose() - base.source.row(i));
        }
        const CoordVector x = points[p].source - CoordVector(base.source.row(0).transpose());
        m.source += x * x.transpose();
        m.target += y.squaredNorm();
    }
    return m;
}

/// True if the points fit a similarity transformation much better after a reflection.
bool isMirrored(const Moments& m, const Setup& setup)
{
    if (setup.settings.model == TransformModel::AFFINE_2D) return false;    // it may reflect
    if (!std::all_of(setup.estimated.begin(), setup.estimated.end(), [](bool e) { return e; })) {
        return false;
    }
    const Eigen::JacobiSVD<Eigen::MatrixXd> svd(m.cross, Eigen::ComputeFullU | Eigen::ComputeFullV);
    const double all  = svd.singularValues().sum();
    const double last = 2.0 * svd.singularValues()(setup.dim - 1);
    const bool   reflects = (svd.matrixU() * svd.matrixV().transpose()).determinant() < 0.0;
    // Sum of squares of the best similarity: |y|^2 - gain^2 / |x|^2.
    const auto rest = [&](double gain) { return m.target - gain * gain / m.source.trace(); };
    const double misfit = rest(all - last);
    return reflects && misfit > MIN_MISFIT * m.target && rest(all) < MIRROR_RATIO * misfit;
}

/// Parameters of the matrix without weights.
MatrixParameters startValues(const std::vector<IdenticalPoint>& points,
                             const std::vector<std::size_t>& used, const Setup& setup,
                             const Base& base, const Moments& moments)
{
    const TransformModel model  = setup.settings.model;
    const CoordMatrix&   h      = moments.cross;
    MatrixParameters     p      = MatrixParameters::Zero(setup.count() - setup.dim);
    const int            angles = angleCount(model);
    const auto isFree = [&](int k) {
        return setup.estimated[static_cast<std::size_t>(setup.dim + k)];
    };

    if (model == TransformModel::AFFINE_2D) {
        const Eigen::FullPivLU<Eigen::Matrix2d> lu(moments.source);
        if (!(lu.rcond() > MIN_RCOND)) throw undetermined();
        const Eigen::Matrix2d a = Eigen::Matrix2d(h) * lu.inverse();
        p << a(0, 0), a(0, 1), a(1, 0), a(1, 1);
        return p;
    }
    // The rotation maximises the sum of R(i, j) * h(i, j).
    if (setup.dim == 2) {
        p(0) = std::atan2(h(1, 0) - h(0, 1), h(0, 0) + h(1, 1));
    } else if (isFree(0) && isFree(1) && isFree(2)) {
        const Eigen::JacobiSVD<Eigen::MatrixXd> svd(h, Eigen::ComputeFullU | Eigen::ComputeFullV);
        Eigen::Vector3d sign = Eigen::Vector3d::Ones();
        if ((svd.matrixU() * svd.matrixV().transpose()).determinant() < 0.0) sign.z() = -1.0;
        const Eigen::Matrix3d r = svd.matrixU() * sign.asDiagonal() * svd.matrixV().transpose();
        p(0) = std::atan2(r(2, 1), r(2, 2));
        p(1) = std::asin(std::clamp(-r(2, 0), -1.0, 1.0));
        p(2) = std::atan2(r(1, 0), r(0, 0));
    } else {
        const auto   steps = [&](int axis) { return isFree(axis) ? START_STEPS : 1; };
        const double step  = 2.0 * std::numbers::pi / START_STEPS;
        double       best  = -std::numeric_limits<double>::infinity();
        for (int x = 0; x < steps(0); ++x) {
            for (int y = 0; y < steps(1); ++y) {
                for (int z = 0; z < steps(2); ++z) {
                    const double gain =
                        rotation3d(x * step, y * step, z * step).cwiseProduct(h).sum();
                    if (gain <= best) continue;
                    best = gain;
                    p.head(3) << x * step, y * step, z * step;
                }
            }
        }
    }
    if (p.size() > angles && isFree(angles)) {
        const CoordMatrix r    = matrixOf(model, p);     // the scale is still zero
        double            size = 0.0;
        for (const std::size_t i : used) {
            size += reducedProduct(r, points[i].source, base).squaredNorm();
        }
        const double gain = r.cwiseProduct(h).sum();
        if (gain > 0.0 && size > 0.0) p(angles) = gain / size - 1.0;
    }
    return p;
}

/// Linearised equations of one point multiplied by the inverse Cholesky factor of its covariance.
struct WeightedPoint {
    Block       design;
    CoordVector misclosure;
    CoordMatrix factor;        // lower Cholesky factor of the covariance
};

CoordMatrix choleskyFactor(const CoordMatrix& covariance, const std::string& id)
{
    const Eigen::LLT<CoordMatrix> llt(covariance);
    const CoordMatrix             l = llt.matrixL();
    if (llt.info() != Eigen::Success || !(l.diagonal().minCoeff() > 0.0) || !l.allFinite()) {
        throw DataException("Point '" + id + "': the accuracy of its coordinates must not be zero "
                            "in both systems, and the covariance matrix must be valid.");
    }
    return l;
}

CoordMatrix misclosureCovariance(const IdenticalPoint& p, const CoordMatrix& matrix,
                                 bool knownAccuracy)
{
    if (!knownAccuracy) return CoordMatrix::Identity(matrix.rows(), matrix.cols());
    const CoordMatrix q = p.targetCovariance + matrix * p.sourceCovariance * matrix.transpose();
    return 0.5 * (q + q.transpose());
}

/// The point is linearised at the adjusted source coordinates: this gives the exact minimum.
WeightedPoint weightedPoint(const IdenticalPoint& p, const State& s, const CoordMatrix& m,
                            const std::vector<CoordMatrix>& derivatives, const Base& base,
                            const Setup& setup)
{
    WeightedPoint w;
    w.misclosure = p.target - base.target - s.shift - reducedProduct(m, p.source, base);
    w.factor     = choleskyFactor(misclosureCovariance(p, m, setup.settings.knownAccuracy), p.id);
    const auto        l        = w.factor.triangularView<Eigen::Lower>();
    const CoordVector weighted = l.solve(w.misclosure);

    CoordVector adjusted = p.source;
    if (setup.settings.knownAccuracy) {
        adjusted += p.sourceCovariance * m.transpose()
                    * w.factor.transpose().triangularView<Eigen::Upper>().solve(weighted);
    }
    w.design     = l.solve(jacobian(derivatives, adjusted, base, setup.estimated));
    w.misclosure = weighted;
    return w;
}

/// Result of the adjustment of the used points.
struct Adjustment {
    State           state;
    Eigen::MatrixXd cofactor;
    double          vTPv{0.0};
    int             iterations{0};
    bool            mirrored{false};
};

Adjustment adjust(const std::vector<IdenticalPoint>& points, const std::vector<std::size_t>& used,
                  const Setup& setup, const Base& base)
{
    const TransformModel      model = setup.settings.model;
    std::vector<Eigen::Index> free;
    for (Eigen::Index k = 0; k < setup.count(); ++k) {
        if (setup.estimated[static_cast<std::size_t>(k)]) free.push_back(k);
    }
    const auto columns = static_cast<Eigen::Index>(free.size());
    const auto rows    = setup.dim * static_cast<Eigen::Index>(used.size());

    double extent = 0.0;
    for (const std::size_t p : used) {
        for (Eigen::Index i = 0; i < setup.dim; ++i) {
            extent = std::max(extent, (points[p].source.transpose() - base.source.row(i))
                                          .cwiseAbs().maxCoeff());
        }
    }

    const Moments moments = momentsOf(points, used, setup, base);
    Adjustment    a;
    a.mirrored     = isMirrored(moments, setup);
    a.state.shift  = CoordVector::Zero(setup.dim);
    a.state.matrix = startValues(points, used, setup, base, moments);
    for (a.iterations = 1; a.iterations <= MAX_ITERATIONS; ++a.iterations) {
        const CoordMatrix matrix      = matrixOf(model, a.state.matrix);
        const auto        derivatives = matrixDerivatives(model, a.state.matrix);
        Eigen::MatrixXd   design(rows, columns);
        Eigen::VectorXd   misclosure(rows);
        for (std::size_t i = 0; i < used.size(); ++i) {
            const WeightedPoint w =
                weightedPoint(points[used[i]], a.state, matrix, derivatives, base, setup);
            const auto row = setup.dim * static_cast<Eigen::Index>(i);
            for (Eigen::Index k = 0; k < columns; ++k) {
                design.block(row, k, setup.dim, 1) = w.design.col(free[static_cast<std::size_t>(k)]);
            }
            misclosure.segment(row, setup.dim) = w.misclosure;
        }
        // Metres, radians and the scale have columns of very different size.
        const Eigen::RowVectorXd norms = design.colwise().norm();
        if (!(norms.minCoeff() > 0.0)) throw undetermined();
        for (Eigen::Index k = 0; k < columns; ++k) design.col(k) /= norms(k);
        const Eigen::MatrixXd normal = design.transpose() * design;
        const Eigen::VectorXd eigen =
            Eigen::SelfAdjointEigenSolver<Eigen::MatrixXd>(normal, Eigen::EigenvaluesOnly)
                .eigenvalues();
        if (!(eigen(0) > MIN_RCOND * eigen(columns - 1))) throw undetermined();

        const LsqResult       lsq  = LsqSolver::solve(design, misclosure);
        const Eigen::VectorXd step = lsq.coefficients.cwiseQuotient(norms.transpose());
        a.vTPv     = lsq.vTPv;
        a.cofactor = Eigen::MatrixXd::Zero(setup.count(), setup.count());
        double change = 0.0;
        for (Eigen::Index k = 0; k < columns; ++k) {
            const Eigen::Index parameter = free[static_cast<std::size_t>(k)];
            const bool         isShift   = parameter < setup.dim;
            (isShift ? a.state.shift(parameter) : a.state.matrix(parameter - setup.dim)) += step(k);
            change = std::max(change, std::abs(step(k)) * (isShift ? 1.0 : extent));
            for (Eigen::Index m = 0; m < columns; ++m) {
                a.cofactor(parameter, free[static_cast<std::size_t>(m)]) =
                    lsq.cofactorX(k, m) / (norms(k) * norms(m));
            }
        }
        const int  angles    = angleCount(model);
        const bool collapsed = angles > 0 && a.state.matrix.size() > angles
                               && !(a.state.matrix(angles) > -1.0);
        if (!std::isfinite(change) || collapsed) break;
        if (change <= CONVERGENCE * extent * matrixOf(model, a.state.matrix).norm()) return a;
    }
    throw ConvergenceException("The transformation did not converge. Check that both files hold "
                               "the same points with the same units and order of the axes.");
}

/// Residuals and tests of all points, the used and the left out ones.
void testPoints(HelmertEstimate& e, const std::vector<IdenticalPoint>& points,
                const std::vector<bool>& isUsed, const Adjustment& a, const Base& base,
                const Setup& setup)
{
    const TransformModel model       = setup.settings.model;
    const CoordMatrix    matrix      = matrixOf(model, a.state.matrix);
    const auto           derivatives = matrixDerivatives(model, a.state.matrix);
    const auto           dim         = static_cast<double>(setup.dim);
    e.points.resize(points.size());
    for (std::size_t i = 0; i < points.size(); ++i) {
        HelmertResidual&    r = e.points[i];
        const WeightedPoint w = weightedPoint(points[i], a.state, matrix, derivatives, base, setup);
        const double        sign = isUsed[i] ? -1.0 : 1.0;
        // Covariance of the weighted residual; for a used point it is its redundancy matrix.
        const CoordMatrix q = CoordMatrix::Identity(setup.dim, setup.dim)
                              + CoordMatrix(sign * w.design * a.cofactor * w.design.transpose());
        r.used       = isUsed[i];
        r.residual   = w.factor * w.misclosure;
        r.covariance = e.varianceFactor * w.factor * q * w.factor.transpose();
        r.redundancy = isUsed[i] ? std::clamp(q.trace() / dim, 0.0, 1.0) : 1.0;
        r.pValue     = NOT_A_NUMBER;
        r.statistic  = NOT_A_NUMBER;

        const Eigen::SelfAdjointEigenSolver<CoordMatrix> eigen(q);
        if (!(eigen.eigenvalues()(0) > MIN_REDUNDANCY)) continue;
        const CoordVector rotated = eigen.eigenvectors().transpose() * w.misclosure;
        const double      t = (rotated.array().square() / eigen.eigenvalues().array()).sum();
        r.statistic = t;
        if (!setup.settings.scaleBySigma0) {
            r.pValue = 1.0 - stats::chi2Cdf(t, dim);
        } else {
            // The variance must come from the other points only.
            const double rest    = isUsed[i] ? a.vTPv - t : a.vTPv;
            const double restDof = isUsed[i] ? e.dof - dim : e.dof;
            if (!(restDof > 0.0)) continue;
            // P(F(d, n) > x) = P(F(n, d) < 1 / x), without a loss of digits for a small one.
            if (t > 0.0) r.pValue = rest > 0.0
                ? stats::fCdf((rest / restDof) / (t / dim), restDof, dim) : 0.0;
            else r.pValue = 1.0;
        }
        r.suspicious = r.pValue < setup.settings.significance;
    }
}

} // namespace

// -----------------------------------------------------------------------------
//  Models and transformations
// -----------------------------------------------------------------------------

int dimensionOf(TransformModel model) noexcept
{
    return model == TransformModel::SIMILARITY_3D ? 3 : 2;
}

std::vector<std::string> parameterNames(TransformModel model)
{
    switch (model) {
        case TransformModel::SIMILARITY_3D: return {"TX", "TY", "TZ", "RX", "RY", "RZ", "scale"};
        case TransformModel::CONGRUENT_2D:  return {"TX", "TY", "R"};
        case TransformModel::SIMILARITY_2D: return {"TX", "TY", "R", "scale"};
        case TransformModel::AFFINE_2D:     break;
    }
    return {"TX", "TY", "A11", "A12", "A21", "A22"};
}

CoordVector LinearTransform::apply(const CoordVector& source) const
{
    return translation + matrix * source;
}

LinearTransform similarity3d(const Eigen::Vector3d& translation, const Eigen::Vector3d& rotation,
                             double scale)
{
    return {translation, (1.0 + scale) * rotation3d(rotation.x(), rotation.y(), rotation.z())};
}

LinearTransform similarity2d(const Eigen::Vector2d& translation, double rotation, double scale)
{
    return {translation, (1.0 + scale) * rotation2d(rotation)};
}

CoordMatrix HelmertEstimate::transformedCovariance(const CoordVector& source,
                                                   const CoordMatrix& sourceCovariance) const
{
    const Eigen::Index      dim  = transform.translation.size();
    const Base              base{m_basePoints, CoordVector::Zero(dim)};
    const std::vector<bool> all(static_cast<std::size_t>(parameters.size()), true);
    // The fixed parameters have zero covariance.
    const Block j = jacobian(matrixDerivatives(model, parameters.tail(parameters.size() - dim)),
                             source, base, all);
    return transform.matrix * sourceCovariance * transform.matrix.transpose()
           + CoordMatrix(j * m_reducedCovariance * j.transpose());
}

// -----------------------------------------------------------------------------
//  Estimation
// -----------------------------------------------------------------------------

HelmertEstimate estimateHelmert(const std::vector<IdenticalPoint>& points,
                                const HelmertSettings&             input)
{
    Setup setup;
    setup.settings = input;
    setup.dim      = dimensionOf(input.model);
    if (!input.knownAccuracy) setup.settings.scaleBySigma0 = true;   // nothing else is known
    if (input.model == TransformModel::SIMILARITY_3D) {
        setup.estimated.assign(input.estimated.begin(), input.estimated.end());
    } else {
        setup.estimated.assign(parameterNames(input.model).size(), true);
    }
    const auto dim   = static_cast<int>(setup.dim);
    const auto count = static_cast<int>(
        std::count(setup.estimated.begin(), setup.estimated.end(), true));
    if (count == 0) throw ConfigException("At least one parameter must be estimated.");
    for (const IdenticalPoint& p : points) {
        if (p.source.size() != dim || p.target.size() != dim) {
            throw DataException("Point '" + p.id + "' must have " + std::to_string(dim)
                                + " coordinates in both systems.");
        }
    }

    std::vector<bool>        isUsed(points.size(), true);
    std::vector<std::size_t> used(points.size());
    std::iota(used.begin(), used.end(), std::size_t{0});

    for (;;) {
        HelmertEstimate e;
        e.model = input.model;
        e.dof   = dim * static_cast<int>(used.size()) - count;
        if (e.dof < 0 || used.empty() || (e.dof == 0 && !input.knownAccuracy)) {
            throw DataException(std::to_string(used.size()) + " identical points are not enough for "
                                + std::to_string(count) + " parameters"
                                + (e.dof == 0 ? " and their accuracy." : "."));
        }
        const Base       base = basePoints(points, used, setup, e.centroid);
        const Adjustment a    = adjust(points, used, setup, base);

        e.iterations   = a.iterations;
        e.mirrored     = a.mirrored;
        e.sigma0       = e.dof > 0 ? std::sqrt(a.vTPv / e.dof) : NOT_A_NUMBER;
        e.globalPValue = NOT_A_NUMBER;
        if (e.dof > 0 && input.knownAccuracy) {
            const double lower = stats::chi2Cdf(a.vTPv, e.dof);
            e.globalPValue     = 2.0 * std::min(lower, 1.0 - lower);
        }
        if (setup.settings.scaleBySigma0 && e.dof > 0) e.varianceFactor = e.sigma0 * e.sigma0;

        // Shifts at the origin from those at the base points.
        e.transform.matrix      = matrixOf(input.model, a.state.matrix);
        e.transform.translation = CoordVector::Zero(dim);
        const auto      derivatives = matrixDerivatives(input.model, a.state.matrix);
        Eigen::MatrixXd toOrigin    = Eigen::MatrixXd::Identity(setup.count(), setup.count());
        for (int i = 0; i < dim; ++i) {
            const CoordVector b = base.source.row(i).transpose();
            e.transform.translation(i) =
                base.target(i) + a.state.shift(i) - e.transform.matrix.row(i).dot(b);
            for (std::size_t k = 0; k < derivatives.size(); ++k) {
                toOrigin(i, dim + static_cast<Eigen::Index>(k)) = -derivatives[k].row(i).dot(b);
            }
        }
        e.parameters.resize(setup.count());
        e.parameters << e.transform.translation, a.state.matrix;
        for (int k = 0; k < angleCount(input.model); ++k) {     // to (-pi, pi]
            e.parameters(dim + k) = std::remainder(e.parameters(dim + k), 2.0 * std::numbers::pi);
        }
        e.m_reducedCovariance = e.varianceFactor * a.cofactor;
        e.m_basePoints        = base.source;
        e.covariance          = toOrigin * e.m_reducedCovariance * toOrigin.transpose();
        e.centroidShift       = base.target + a.state.shift
                                + reducedProduct(e.transform.matrix, e.centroid, base) - e.centroid;
        e.centroidCovariance  =
            e.transformedCovariance(e.centroid, CoordMatrix::Zero(dim, dim));
        testPoints(e, points, isUsed, a, base, setup);
        if (!input.removeOutliers) return e;

        // Only the worst point is left out: its error spoils the residuals of the others.
        std::size_t worst = points.size();
        for (const std::size_t i : used) {
            if (e.points[i].suspicious
                && (worst == points.size()
                    || e.points[i].statistic > e.points[worst].statistic)) {
                worst = i;
            }
        }
        if (worst == points.size() || e.dof <= dim) return e;
        isUsed[worst] = false;
        std::erase(used, worst);
    }
}

} // namespace loki::geodesy
