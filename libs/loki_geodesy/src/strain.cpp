#include <loki/geodesy/strain.hpp>

#include <loki/core/exceptions.hpp>
#include <loki/math/naturalNeighbor.hpp>
#include <loki/stats/distributions.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>

using namespace loki;

namespace loki::geodesy {

namespace {

constexpr double NOT_A_NUMBER = std::numeric_limits<double>::quiet_NaN();
constexpr double MIN_EIGEN    = 1.0e-12;     // relative, below it the matrix is singular
constexpr double MIN_CORRELATION = 1.0e-9;  // eigenvalue of a component that is exactly known
constexpr double MIN_WIDTH    = 1.0e-6;      // width / length of a group that is almost a line
constexpr int    UNKNOWNS     = 6;           // two shifts and four derivatives of the movement

Eigen::Index at(std::size_t p) { return static_cast<Eigen::Index>(2 * p); }

double pValue(double statistic, int dimension, int dof)
{
    if (dof < 1) return 1.0 - stats::chi2Cdf(statistic, dimension);
    if (!(statistic > 0.0)) return 1.0;
    // P(F(d, n) > x) = P(F(n, d) < 1 / x), without a loss of digits for a small one.
    return stats::fCdf(dimension / statistic, dof, dimension);
}

/// Fills all values derived from the four derivatives d1/dx1, d1/dx2, d2/dx1, d2/dx2.
void derive(StrainEstimate& s, const Eigen::Vector4d& gradient, const Eigen::Matrix4d& covariance)
{
    Eigen::Matrix<double, 3, 4> toTensor;
    toTensor << 1.0, 0.0, 0.0, 0.0,
                0.0, 0.0, 0.0, 1.0,
                0.0, 0.5, 0.5, 0.0;
    const Eigen::RowVector4d toRotation(0.0, 0.5, -0.5, 0.0);
    s.tensor     = toTensor * gradient;
    s.covariance = toTensor * covariance * toTensor.transpose();
    s.rotation   = {toRotation * gradient,
                    std::sqrt(std::max(0.0, (toRotation * covariance * toRotation.transpose())(0)))};

    const auto sigma = [&s](const Eigen::RowVector3d& j) {
        return std::sqrt(std::max(0.0, (j * s.covariance * j.transpose())(0)));
    };
    const double mean = 0.5 * (s.tensor(0) + s.tensor(1));
    const double half = 0.5 * (s.tensor(0) - s.tensor(1));
    const double e12  = s.tensor(2);
    const double r    = std::hypot(half, e12);
    const Eigen::RowVector3d jMean(0.5, 0.5, 0.0);
    // Without any shear all directions are the same, the first axis is as good as another one.
    const Eigen::RowVector3d jR = r > 0.0 ? Eigen::RowVector3d(0.5 * half / r, -0.5 * half / r, e12 / r)
                                          : Eigen::RowVector3d(0.5, -0.5, 0.0);
    s.largest    = {mean + r, sigma(jMean + jR)};
    s.smallest   = {mean - r, sigma(jMean - jR)};
    s.dilatation = {2.0 * mean, sigma(2.0 * jMean)};
    s.shear      = {2.0 * r, sigma(2.0 * jR)};
    // Extension in the bearing t: mean - half * cos(2 t) + e12 * sin(2 t).
    double bearing = 0.5 * std::atan2(e12, -half);
    if (bearing < 0.0) bearing += std::numbers::pi;
    s.bearing = {bearing, NOT_A_NUMBER};
    if (r > 0.0) {
        const double spread = sigma(Eigen::RowVector3d(0.25 * e12, -0.25 * e12, -0.5 * half) / (r * r));
        // Standard deviation of a direction that can be anything.
        if (spread < std::numbers::pi / std::sqrt(12.0)) s.bearing.sigma = spread;
    }
}

/// Test that there is no strain. Fixed points can leave less than three free components.
double strainPValue(const StrainEstimate& s, int dof)
{
    // Correlations have the same size, unlike the covariances.
    const Eigen::Vector3d scale = s.covariance.diagonal().unaryExpr(
        [](double v) { return v > 0.0 ? 1.0 / std::sqrt(v) : 0.0; });
    const Eigen::Matrix3d c = scale.asDiagonal() * s.covariance * scale.asDiagonal();
    const Eigen::SelfAdjointEigenSolver<Eigen::Matrix3d> eigen(0.5 * (c + c.transpose()));
    const Eigen::Vector3d e = eigen.eigenvectors().transpose() * s.tensor.cwiseProduct(scale);
    double statistic = 0.0;
    int    rank      = 0;
    for (Eigen::Index i = 0; i < 3; ++i) {
        if (!(eigen.eigenvalues()(i) > MIN_CORRELATION)) continue;
        statistic += e(i) * e(i) / eigen.eigenvalues()(i);
        ++rank;
    }
    return rank > 0 ? pValue(statistic, rank, dof) : NOT_A_NUMBER;
}

/// Narrowness of a group: sqrt of the ratio of its moments, and the size.
struct Shape {
    Eigen::Vector2d centre{Eigen::Vector2d::Zero()};
    double          size{0.0};
    double          width{0.0};
};

Shape shapeOf(const std::vector<Eigen::Vector2d>& positions, const std::vector<std::size_t>& group)
{
    Shape        s;
    const double n = static_cast<double>(group.size());
    for (const std::size_t p : group) s.centre += positions[p] / n;
    Eigen::Matrix2d moments = Eigen::Matrix2d::Zero();
    for (const std::size_t p : group) {
        const Eigen::Vector2d d = positions[p] - s.centre;
        moments += d * d.transpose() / n;
    }
    const Eigen::Vector2d values = moments.selfadjointView<Eigen::Lower>().eigenvalues();
    s.size  = std::sqrt(std::max(0.0, values(1)));
    s.width = s.size > 0.0 ? std::sqrt(std::max(0.0, values(0))) / s.size : 0.0;
    return s;
}

} // namespace

StrainEstimate estimateStrain(const std::vector<Eigen::Vector2d>& positions,
                              const std::vector<Eigen::Vector2d>& movements,
                              const Eigen::MatrixXd& covariance,
                              const std::vector<std::size_t>& group, double significance, int dof)
{
    if (group.size() < 3) throw DataException("The strain needs at least 3 points.");
    if (movements.size() != positions.size() || covariance.rows() != at(positions.size())
        || covariance.cols() != covariance.rows()) {
        throw DataException("The strain needs a movement and an accuracy of every point.");
    }
    const Shape shape = shapeOf(positions, group);
    if (!(shape.width > MIN_WIDTH)) {
        throw DataException("The strain cannot be computed, the points are on a line.");
    }
    const Eigen::Index rows = at(group.size());
    Eigen::MatrixXd    design(rows, UNKNOWNS);
    Eigen::VectorXd    d(rows);
    Eigen::MatrixXd    c(rows, rows);
    design.setZero();
    for (std::size_t i = 0; i < group.size(); ++i) {
        const Eigen::RowVector2d x = (positions[group[i]] - shape.centre).transpose() / shape.size;
        design.block<2, 2>(at(i), 0).setIdentity();
        design.block<1, 2>(at(i), 2)     = x;
        design.block<1, 2>(at(i) + 1, 4) = x;
        d.segment<2>(at(i))              = movements[group[i]];
        for (std::size_t k = 0; k < group.size(); ++k) {
            c.block<2, 2>(at(i), at(k)) = covariance.block<2, 2>(at(group[i]), at(group[k]));
        }
    }

    StrainEstimate s;
    s.centre = shape.centre;
    s.dof    = static_cast<int>(rows) - UNKNOWNS;
    Eigen::VectorXd q;
    Eigen::MatrixXd cq;
    if (s.dof == 0) {
        const Eigen::MatrixXd inverse = design.fullPivLu().inverse();
        q  = inverse * d;
        cq = inverse * c * inverse.transpose();
        s.sigma0 = s.homogeneityPValue = NOT_A_NUMBER;
    } else {
        // Additional variance of the unknowns does not change them and makes the matrix regular
        // when the network behind the movements was free.
        const double variance = c.trace() / static_cast<double>(rows);
        c += variance * design * design.transpose();
        const Eigen::SelfAdjointEigenSolver<Eigen::MatrixXd> eigen(c);
        if (!(eigen.eigenvalues()(0) > MIN_EIGEN * eigen.eigenvalues()(rows - 1))) {
            throw DataException("The strain cannot be computed, the covariance matrix of the "
                                "movements is singular.");
        }
        const Eigen::MatrixXd weight = eigen.eigenvectors()
                                       * eigen.eigenvalues().cwiseInverse().asDiagonal()
                                       * eigen.eigenvectors().transpose();
        const Eigen::MatrixXd inverse = (design.transpose() * weight * design).fullPivLu().inverse();
        q  = inverse * design.transpose() * weight * d;
        cq = inverse - variance * Eigen::MatrixXd::Identity(UNKNOWNS, UNKNOWNS);
        const Eigen::VectorXd v         = d - design * q;
        const double          statistic = std::max(0.0, v.dot(weight * v));
        s.sigma0            = std::sqrt(statistic / s.dof);
        s.homogeneityPValue = pValue(statistic, s.dof, dof);
        s.scaled            = s.homogeneityPValue < significance && s.sigma0 > 1.0;
        if (s.scaled) cq *= s.sigma0 * s.sigma0;
    }
    derive(s, q.tail<4>() / shape.size, cq.bottomRightCorner<4, 4>() / (shape.size * shape.size));
    // The scale from the fit has its own redundancy.
    s.pValue = strainPValue(s, s.scaled ? s.dof : dof);
    return s;
}

std::vector<TriangleStrain> triangleStrains(const std::vector<Eigen::Vector2d>& positions,
                                            const std::vector<Eigen::Vector2d>& movements,
                                            const Eigen::MatrixXd& covariance, double minAngleRad,
                                            int dof)
{
    std::vector<TriangleStrain> out;
    if (positions.size() < 3) return out;
    std::vector<std::size_t> all(positions.size());
    for (std::size_t p = 0; p < all.size(); ++p) all[p] = p;
    const Eigen::Vector2d            centre = shapeOf(positions, all).centre;
    std::vector<math::SpatialPoint>  points;
    for (const Eigen::Vector2d& p : positions) {
        points.push_back({p.x() - centre.x(), p.y() - centre.y(), 0.0});
    }
    const math::Triangulation mesh = math::buildDelaunay(points);
    for (const math::Triangulation::Triangle& t : mesh.triangles) {
        if (std::min({t.v[0], t.v[1], t.v[2]}) < mesh.nSuper) continue;
        TriangleStrain r;
        for (std::size_t k = 0; k < 3; ++k) {
            r.points[k] = static_cast<std::size_t>(t.v[k] - mesh.nSuper);
        }
        double angle    = std::numbers::pi;
        double variance = 0.0;
        for (std::size_t k = 0; k < 3; ++k) {
            const Eigen::Vector2d a = positions[r.points[(k + 1) % 3]] - positions[r.points[k]];
            const Eigen::Vector2d b = positions[r.points[(k + 2) % 3]] - positions[r.points[k]];
            angle     = std::min(angle, std::abs(std::atan2(a.x() * b.y() - a.y() * b.x(), a.dot(b))));
            variance += covariance.block<2, 2>(at(r.points[k]), at(r.points[k])).trace();
        }
        if (angle < minAngleRad || !(variance > 0.0)) continue;
        std::sort(r.points.begin(), r.points.end());
        r.strain = estimateStrain(positions, movements, covariance,
                                  {r.points.begin(), r.points.end()}, 1.0, dof);
        out.push_back(r);
    }
    std::sort(out.begin(), out.end(), [](const TriangleStrain& a, const TriangleStrain& b) {
        return a.points < b.points;
    });
    return out;
}

} // namespace loki::geodesy
