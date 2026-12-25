#pragma once

#include <Eigen/Dense>

namespace loki::math {

/**
 * @brief Standard (1 sigma) error ellipse of two coordinates.
 */
struct ErrorEllipse {
    double a       {0.0};  ///< Semi-major axis, unit of the coordinates.
    double b       {0.0};  ///< Semi-minor axis, unit of the coordinates.
    double angleRad{0.0};  ///< Major axis, from the first towards the second axis, (-pi/2, pi/2].
};

/**
 * @brief Error ellipse of a 2x2 covariance matrix.
 *
 * Multiply the semi-axes by confidenceScale(p, 2) for the ellipse that
 * contains the point with probability p.
 *
 * @param cov Symmetric positive semi-definite covariance, both coordinates in one unit.
 * @throws DataException if cov is not finite or not positive semi-definite.
 */
[[nodiscard]] ErrorEllipse errorEllipse(const Eigen::Matrix2d& cov);

/**
 * @brief Factor from 1 sigma to a confidence region in `dimension` coordinates.
 *
 * sqrt of the chi-square quantile; 1.960 for one coordinate, 2.448 for the
 * ellipse and 2.795 for the ellipsoid at 95 %.
 *
 * @param probability Confidence level in (0, 1).
 * @param dimension   Number of coordinates, >= 1.
 * @throws ConfigException for arguments out of range.
 */
[[nodiscard]] double confidenceScale(double probability, int dimension);

/**
 * @brief Radius of the Helmert curve: standard deviation in one direction.
 *
 * The Helmert curve is the pedal curve of the error ellipse. It touches the
 * ellipse at the ends of both axes and lies outside it everywhere else.
 *
 * @param cov      Covariance as in errorEllipse().
 * @param angleRad Direction from the first towards the second axis [rad].
 */
[[nodiscard]] double helmertRadius(const Eigen::Matrix2d& cov, double angleRad) noexcept;

} // namespace loki::math
