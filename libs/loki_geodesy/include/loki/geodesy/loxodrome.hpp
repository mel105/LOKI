#pragma once

#include <loki/math/ellipsoid.hpp>

namespace loki::geodesy {

/// @brief Point on a loxodrome.
struct LoxodromePoint {
    double lat;  ///< [deg]
    double lon;  ///< [deg, -180..180]
};

/**
 * @brief Loxodrome (rhumb line): line with a constant azimuth between two points.
 *
 * It is longer than the geodesic, but a ship or an aircraft follows it with one
 * course. On the Mercator map it is a straight line. Of the two ways around the
 * Earth the shorter one in longitude is taken.
 *
 * The formulas do not lose digits for lines close to a parallel; the length of a
 * line across the Earth is right to better than 0.01 mm.
 */
class Loxodrome {
public:

    /**
     * @brief Line between two points.
     * @param lat1Deg Latitude of the start point [deg].
     * @param lon1Deg Longitude of the start point [deg].
     * @param lat2Deg Latitude of the end point [deg].
     * @param lon2Deg Longitude of the end point [deg].
     * @param ell     Reference ellipsoid, or meanSphere().
     * @throws DataException for a latitude outside [-90, 90] or a value that is not finite.
     */
    Loxodrome(double lat1Deg, double lon1Deg, double lat2Deg, double lon2Deg,
              const loki::math::Ellipsoid& ell);

    /// @brief Length [m].
    [[nodiscard]] double length() const noexcept { return m_length; }

    /// @brief Constant azimuth from the start [deg, 0..360).
    [[nodiscard]] double azimuthDeg() const noexcept { return m_azimuthDeg; }

    /**
     * @brief Point at a part of the length.
     * @param share 0 = start, 1 = end.
     * @throws DataException for a share outside [0, 1].
     */
    [[nodiscard]] LoxodromePoint point(double share) const;

private:
    loki::math::Ellipsoid m_ell;
    double m_lat1, m_lon1, m_lat2;   ///< [deg]
    double m_dLon;                   ///< [rad]
    double m_meridianArc;            ///< Between the two parallels, positive to the north [m].
    double m_dPsi;                   ///< Difference of the isometric latitudes.
    double m_length;
    double m_azimuthDeg;
};

} // namespace loki::geodesy
