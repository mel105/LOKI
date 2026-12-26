#pragma once

#include <loki/geodesy/coordConverter.hpp>
#include <loki/math/ellipsoid.hpp>

#include <Eigen/Dense>
#include <cstdint>

namespace loki::geodesy {

/**
 * @brief Comparison of the propagated covariance with a Monte Carlo simulation.
 *
 * Everything is in metres: angles are lengths along the meridian and the parallel.
 */
struct PropagationCheck {
    Eigen::MatrixXd samples;              ///< Simulated minus converted point, N x samples [m].
    Eigen::VectorXd shift;                ///< Mean of the samples [m].
    Eigen::MatrixXd covariance;           ///< Covariance of the samples [m^2].
    double          covariancePValue{1.0};///< Test that the propagated covariance is right.
    double          shiftPValue{1.0};     ///< Test that the mean of the samples is zero.
};

/// @brief Settings of the simulation.
struct SimulationSettings {
    int           samples{5000};
    std::uint32_t seed{42};
    std::uint32_t stream{0};  ///< Index of the point: each point has its own random numbers.
};

/**
 * @brief Matrix L with L * L^T = covariance, also for a singular covariance.
 * @throws DataException if the covariance is not positive semi-definite.
 */
[[nodiscard]] Eigen::MatrixXd covarianceFactor(const Eigen::MatrixXd& covariance);

/**
 * @brief Covariance with the angles in metres, see metresPerUnit().
 */
[[nodiscard]] Eigen::MatrixXd covarianceInMetres(const Eigen::MatrixXd& covariance,
                                                 InputCoordSystem system,
                                                 const Eigen::VectorXd& position,
                                                 const loki::math::Ellipsoid& ell);

/**
 * @brief Simulates a point with the given accuracy and converts every sample exactly.
 *
 * The propagated covariance comes from the Jacobian, i.e. from formulas
 * linearised at the point. The simulation has no such approximation. Two tests
 * compare them, both allow for the number of samples:
 *  - likelihood ratio test of the covariance matrix,
 *  - chi-square test of the mean, which moves when the linearisation is poor.
 *
 * @param converter  Conversion to check.
 * @param position   Input point.
 * @param covariance Its covariance, in the units of the position.
 * @param ell        Ellipsoid of geodetic coordinates.
 * @param settings   Number of samples and seed.
 * @throws DataException if the covariance is not positive semi-definite.
 */
[[nodiscard]] PropagationCheck checkPropagation(const CoordConverter& converter,
                                                const Eigen::VectorXd& position,
                                                const Eigen::MatrixXd& covariance,
                                                const loki::math::Ellipsoid& ell,
                                                const SimulationSettings& settings);

} // namespace loki::geodesy
