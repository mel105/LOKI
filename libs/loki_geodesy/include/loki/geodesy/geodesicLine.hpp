#pragma once

#include <loki/math/ellipsoid.hpp>

namespace loki::geodesy {

/**
 * @brief How a geodesic reacts to a small move or turn at its start.
 *
 * Needed for the accuracy of both geodetic problems, see geodesicAccuracy.hpp.
 */
struct GeodesicScales {
    double reducedLength{ 0.0 };  ///< Shift of the end [m] per 1 rad of turn at the start.
    double scale12{ 1.0 };        ///< Distance of parallel geodesics at the end, 1 at the start.
    double scale21{ 1.0 };        ///< The same from the end to the start.
};

/// @brief Second (inverse) geodetic problem: line between two points.
struct GeodesicResult {
    double         distance;    ///< Length of the shortest line [m]
    double         azimuthFwd;  ///< Azimuth at the start point [deg, 0..360)
    double         azimuthRev;  ///< Azimuth at the end point back to the start [deg, 0..360)
    GeodesicScales scales;
};

/// @brief First (direct) geodetic problem: end of a line.
struct DirectResult {
    double         lat2;        ///< Latitude of the end point [deg]
    double         lon2;        ///< Longitude of the end point [deg, -180..180]
    double         azimuthRev;  ///< Azimuth at the end point back to the start [deg, 0..360)
    GeodesicScales scales;
};

/**
 * @brief Second geodetic problem: length and azimuths of the shortest line.
 *
 * Method of C. F. F. Karney (2013), library GeographicLib: accurate to about
 * 15 nm and it works for all points, also for nearly antipodal ones, where the
 * older Vincenty's iteration fails.
 *
 * The azimuths of identical points have no meaning.
 *
 * @param lat1Deg  Latitude of the start point [deg].
 * @param lon1Deg  Longitude of the start point [deg].
 * @param lat2Deg  Latitude of the end point [deg].
 * @param lon2Deg  Longitude of the end point [deg].
 * @param ell      Reference ellipsoid, or meanSphere().
 * @throws DataException for a latitude outside [-90, 90] or a value that is not finite.
 */
[[nodiscard]] GeodesicResult geodesicInverse(double lat1Deg, double lon1Deg,
                                             double lat2Deg, double lon2Deg,
                                             const loki::math::Ellipsoid& ell);

/**
 * @brief First geodetic problem: end point from the start, azimuth and distance.
 *
 * @param lat1Deg    Latitude of the start point [deg].
 * @param lon1Deg    Longitude of the start point [deg].
 * @param azimuthDeg Azimuth at the start point, from the north clockwise [deg].
 * @param distance   Length of the line on the ellipsoid [m]; negative = backwards.
 * @param ell        Reference ellipsoid, or meanSphere().
 * @throws DataException for a latitude outside [-90, 90] or a value that is not finite.
 */
[[nodiscard]] DirectResult geodesicDirect(double lat1Deg, double lon1Deg,
                                          double azimuthDeg, double distance,
                                          const loki::math::Ellipsoid& ell);

/**
 * @brief Sphere with the IUGG mean radius of the Earth, 6 371 008.8 m.
 *
 * With it the lines are great circles, the same as from the haversine formula.
 */
[[nodiscard]] loki::math::Ellipsoid meanSphere();

} // namespace loki::geodesy
