#pragma once

#include <loki/geodesy/satelliteOrbit.hpp>

#include <Eigen/Dense>

#include <cmath>

/**
 * @file farForces.hpp
 * @brief Forces of the Sun and of the Moon on a satellite (internal).
 */
namespace loki::geodesy {

inline constexpr double GM_SUN       = 1.32712440041e20;       ///< [m^3/s^2], DE440
inline constexpr double GM_MOON      = 4.902800118e12;         ///< [m^3/s^2]
inline constexpr double SUN_PRESSURE = 1361.0 / 299792458.0;   ///< On a black surface at 1 au [N/m^2].
inline constexpr double SUN_DISTANCE = 1.495978707e11;         ///< 1 au [m].

/// Attraction of a far body: of the satellite minus that of the Earth.
inline Eigen::Vector3d tide(const Eigen::Vector3d& body, double gm, const Eigen::Vector3d& position)
{
    const Eigen::Vector3d d = body - position;
    return gm * (d / std::pow(d.norm(), 3) - body / std::pow(body.norm(), 3));
}

/// Acceleration by the pressure of the sunlight.
inline Eigen::Vector3d sunPressure(const Eigen::Vector3d& sun, double areaToMass, const Eigen::Vector3d& position)
{
    const Eigen::Vector3d d     = position - sun;
    const double          ratio = SUN_DISTANCE / d.norm();
    return sunlitFraction(position, sun) * SUN_PRESSURE * areaToMass * ratio * ratio * d.normalized();
}

} // namespace loki::geodesy
