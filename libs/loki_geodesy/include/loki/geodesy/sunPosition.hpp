#pragma once

#include <loki/geodesy/refraction.hpp>
#include <loki/geodesy/skyTime.hpp>

#include <Eigen/Dense>

#include <vector>

namespace loki::geodesy {

/// @brief Place of an observer, ETRS89 or WGS84.
struct SkySite {
    double latitude{0.0};       ///< Geodetic [rad].
    double longitude{0.0};      ///< East positive [rad].
    double height{0.0};         ///< Ellipsoidal [m].
};

/// @brief Position of the Sun from the centre of the Earth, true equator and equinox of date.
struct SunCoordinates {
    double rightAscension{0.0};     ///< In [0, 2 pi) [rad].
    double declination{0.0};        ///< [rad]
    double eclipticLongitude{0.0};  ///< Apparent, in [0, 2 pi) [rad]; 0 = March equinox.
    double distanceAu{1.0};
    /// Time shown by a sundial minus the mean solar time [s].
    double equationOfTime{0.0};
};

/// @brief Position of the Sun in the sky of an observer.
struct SunInSky {
    double azimuth{0.0};            ///< From the north clockwise, in [0, 2 pi) [rad].
    double elevation{0.0};          ///< Centre of the Sun without refraction [rad].
    double hourAngle{0.0};          ///< West positive, in (-pi, pi] [rad].
    double semidiameter{0.0};       ///< [rad]
};

/**
 * @brief Apparent positions of the Sun in an interval of time.
 *
 * The position of the Earth is that of VSOP2000 (eraEpv00), the rotation of the Earth is IAU 2006
 * with the nutation 2000A, both from the ERFA library. They are computed for one instant a day
 * and interpolated, which changes the result by less than 0.001 arcsec. Aberration and light time
 * are included, the motion of the pole (up to 0.6 arcsec) is not.
 */
class SunEphemeris {
public:

    /// @brief Prepares the positions from one instant to another one.
    /// @throws DataException if the last one is before the first one.
    SunEphemeris(const SkyTime& first, const SkyTime& last);

    /// @brief Position from the centre of the Earth.
    /// @throws DataException for a time more than an hour outside the interval.
    [[nodiscard]] SunCoordinates coordinates(const SkyTime& time) const;

    /// @brief Position in the sky of an observer, from the place itself (with the parallax).
    [[nodiscard]] SunInSky inSky(const SkyTime& time, const SkySite& site) const;

private:
    /// Vector to the Sun [au] and the equation of the equinoxes [rad] of one day.
    using Node = Eigen::Vector4d;

    SkyTime           m_first;      ///< Of the first node.
    std::vector<Node> m_nodes;

    [[nodiscard]] Node _at(const SkyTime& time) const;
};

/// @brief Instants of the beginning of the seasons: March, June, September, December.
[[nodiscard]] std::vector<SkyTime> seasons(int year);

} // namespace loki::geodesy
