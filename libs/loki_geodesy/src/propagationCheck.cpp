#include <loki/geodesy/propagationCheck.hpp>

#include <loki/core/exceptions.hpp>
#include <loki/stats/distributions.hpp>

#include <algorithm>
#include <cmath>
#include <random>
#include <vector>

using namespace loki;
using namespace loki::math;

namespace loki::geodesy {

namespace {

constexpr double RANK_TOL    = 1.0e-10;  // eigenvalue of a correlation matrix taken as zero
constexpr double FULL_CIRCLE = 360.0;
constexpr int    MIN_SAMPLES = 100;

/**
 * Decomposition S = scale * V * diag(lambda) * V^T * scale with a correlation
 * matrix in the middle. Coordinates in degrees and metres differ by many
 * orders, so the rank cannot be judged on the covariance itself.
 */
struct ScaledEigen {
    Eigen::VectorXd scale;
    Eigen::MatrixXd vectors;
    Eigen::VectorXd values;
};

ScaledEigen decompose(const Eigen::MatrixXd& covariance)
{
    const Eigen::Index n = covariance.rows();
    if (n == 0 || covariance.cols() != n || !covariance.allFinite()
        || covariance.diagonal().minCoeff() < 0.0) {
        throw DataException("Covariance matrix is not valid: a variance is negative or missing.");
    }
    ScaledEigen e;
    e.scale = covariance.diagonal().cwiseSqrt();
    Eigen::MatrixXd corr = Eigen::MatrixXd::Zero(n, n);
    for (Eigen::Index i = 0; i < n; ++i) {
        for (Eigen::Index j = 0; j < n; ++j) {
            const double d = e.scale(i) * e.scale(j);
            if (d > 0.0) {
                corr(i, j) = covariance(i, j) / d;
            } else if (covariance(i, j) != 0.0) {
                throw DataException("Covariance matrix is not positive semi-definite: "
                                    "a coordinate without variance has a covariance.");
            }
        }
    }
    const Eigen::SelfAdjointEigenSolver<Eigen::MatrixXd> solver(corr);
    if (solver.info() != Eigen::Success || solver.eigenvalues()(0) < -RANK_TOL) {
        throw DataException("Covariance matrix is not positive semi-definite. "
                            "Check the order of the columns and accuracy_format.");
    }
    e.vectors = solver.eigenvectors();
    e.values  = solver.eigenvalues().cwiseMax(0.0);
    return e;
}

double upperTail(double chi2, double dof)
{
    return std::clamp(1.0 - stats::chi2Cdf(std::max(0.0, chi2), dof), 0.0, 1.0);
}

/// Fills the two p-values from the propagated covariance [m^2].
void testAgainst(const Eigen::MatrixXd& propagated, PropagationCheck& check)
{
    const ScaledEigen e = decompose(propagated);
    std::vector<Eigen::Index> kept;
    for (Eigen::Index i = 0; i < e.values.size(); ++i) {
        if (e.values(i) > RANK_TOL) kept.push_back(i);
    }
    if (kept.empty()) return;

    // Whitening: with the right covariance, W * samples has a unit covariance.
    const auto r = static_cast<Eigen::Index>(kept.size());
    Eigen::MatrixXd W = Eigen::MatrixXd::Zero(r, e.scale.size());
    for (Eigen::Index i = 0; i < r; ++i) {
        const Eigen::Index k = kept[static_cast<std::size_t>(i)];
        for (Eigen::Index c = 0; c < e.scale.size(); ++c) {
            if (e.scale(c) > 0.0) W(i, c) = e.vectors(c, k) / (e.scale(c) * std::sqrt(e.values(k)));
        }
    }
    const double n   = static_cast<double>(check.samples.cols());
    const double dim = static_cast<double>(r);
    const double dof = n - 1.0;

    const Eigen::MatrixXd S = W * check.covariance * W.transpose();
    const Eigen::VectorXd lambda =
        Eigen::SelfAdjointEigenSolver<Eigen::MatrixXd>(S, Eigen::EigenvaluesOnly).eigenvalues();
    if (lambda.minCoeff() <= 0.0) {
        check.covariancePValue = 0.0;
    } else {
        const double ratio    = lambda.sum() - lambda.array().log().sum() - dim;
        // Bartlett correction, brings the statistic closer to chi-square.
        const double bartlett = 1.0 - (2.0 * dim + 1.0 - 2.0 / (dim + 1.0)) / (6.0 * dof);
        check.covariancePValue = upperTail(dof * bartlett * ratio, 0.5 * dim * (dim + 1.0));
    }
    check.shiftPValue = upperTail(n * (W * check.shift).squaredNorm(), dim);
}

} // namespace

Eigen::MatrixXd covarianceFactor(const Eigen::MatrixXd& covariance)
{
    const ScaledEigen e = decompose(covariance);
    return e.scale.asDiagonal() * e.vectors * e.values.cwiseSqrt().asDiagonal();
}

Eigen::MatrixXd covarianceInMetres(const Eigen::MatrixXd& covariance, InputCoordSystem system,
                                   const Eigen::VectorXd& position, const Ellipsoid& ell)
{
    // The second block (velocity) has the same units per second.
    const Eigen::VectorXd d = metresPerUnit(system, position, ell).replicate(position.size() / 3, 1);
    return d.asDiagonal() * covariance * d.asDiagonal();
}

PropagationCheck checkPropagation(const CoordConverter& converter,
                                  const Eigen::VectorXd& position,
                                  const Eigen::MatrixXd& covariance,
                                  const Ellipsoid& ell,
                                  const SimulationSettings& settings)
{
    if (settings.samples < MIN_SAMPLES) {
        throw ConfigException("checkPropagation: at least " + std::to_string(MIN_SAMPLES)
                              + " samples are needed.");
    }
    const Eigen::Index        n      = position.size();
    const Eigen::MatrixXd     L      = covarianceFactor(covariance);
    const Eigen::MatrixXd     zero   = Eigen::MatrixXd::Zero(n, n);
    const StateWithCovariance point  = converter.convert(position, covariance);
    const Eigen::VectorXd     metres =
        metresPerUnit(converter.output(), point.position, ell).replicate(n / 3, 1);
    const bool angles = converter.output() == InputCoordSystem::GEOD
                        || converter.output() == InputCoordSystem::SPHERE;

    std::seed_seq              seq{settings.seed, settings.stream};
    std::mt19937_64            rng(seq);
    std::normal_distribution<> normal(0.0, 1.0);

    PropagationCheck check;
    check.samples.resize(n, settings.samples);
    Eigen::VectorXd z(n);
    for (Eigen::Index s = 0; s < check.samples.cols(); ++s) {
        for (Eigen::Index i = 0; i < n; ++i) z(i) = normal(rng);
        Eigen::VectorXd d = converter.convert(position + L * z, zero).position - point.position;
        if (angles) d(1) = std::remainder(d(1), FULL_CIRCLE);   // samples across 180 deg
        check.samples.col(s) = metres.cwiseProduct(d);
    }

    check.shift = check.samples.rowwise().mean();
    const Eigen::MatrixXd centred = check.samples.colwise() - check.shift;
    check.covariance = centred * centred.transpose()
                       / static_cast<double>(check.samples.cols() - 1);

    testAgainst(covarianceInMetres(point.covariance, converter.output(), point.position, ell), check);
    return check;
}

} // namespace loki::geodesy
