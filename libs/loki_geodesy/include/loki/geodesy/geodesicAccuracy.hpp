#pragma once

#include <loki/geodesy/geodesicLine.hpp>
#include <loki/math/ellipsoid.hpp>

#include <Eigen/Dense>

namespace loki::geodesy {

/**
 * @file geodesicAccuracy.hpp
 * @brief Law of propagation of errors for both geodetic problems.
 *
 * Moves of a point are metres on the ellipsoid to the north and to the east.
 * The derivatives come from the reduced length and the scales of the geodesic,
 * they are exact also for lines across continents. The change of an azimuth
 * contains the convergence of meridians: after a move to the east the north has
 * a different direction.
 */

/// @brief Derivatives of (distance [m], azimuth at the start, azimuth at the end [rad])
/// by (north 1, east 1, north 2, east 2) [m].
using InverseJacobian = Eigen::Matrix<double, 3, 4>;

/// @brief Derivatives of (north 2, east 2) [m] by (north 1, east 1 [m], azimuth [rad],
/// distance [m]).
using DirectJacobian = Eigen::Matrix<double, 2, 4>;

/**
 * @brief Derivatives of the second geodetic problem.
 *
 * @param line    Result of geodesicInverse().
 * @param lat1Deg Latitude of the start point [deg].
 * @param lat2Deg Latitude of the end point [deg].
 * @param ell     The ellipsoid of the line.
 * @throws DataException if the points are identical, exactly opposite on the Earth, or at
 *         a pole: an azimuth has no derivative there.
 */
[[nodiscard]] InverseJacobian inverseJacobian(const GeodesicResult& line, double lat1Deg,
                                              double lat2Deg, const loki::math::Ellipsoid& ell);

/**
 * @brief Derivatives of the first geodetic problem.
 *
 * @param line       Result of geodesicDirect().
 * @param lat1Deg    Latitude of the start point [deg].
 * @param azimuthDeg Azimuth at the start point [deg].
 * @param ell        The ellipsoid of the line.
 * @throws DataException if the start point is at a pole.
 */
[[nodiscard]] DirectJacobian directJacobian(const DirectResult& line, double lat1Deg,
                                            double azimuthDeg, const loki::math::Ellipsoid& ell);

} // namespace loki::geodesy
