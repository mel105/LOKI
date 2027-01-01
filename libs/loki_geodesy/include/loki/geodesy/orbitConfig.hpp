#pragma once

#include <loki/geodesy/skyConfig.hpp>

#include <string>

namespace loki {

/// @brief Forces of the computed orbit besides the point mass (JSON section "orbit.forces").
struct OrbitForcesConfig {
    int  gravityDegree{ 12 };           ///< Terms of the gravity field, 0 = point mass, 2 = flattening, at most 20.
    bool sun{ true };
    bool moon{ true };
    double sunlight{ 0.0 };             ///< Pressure of the sunlight, coefficient * area / mass [m^2/kg] (JSON "sunlight_m2_kg").
};

/// @brief Determination of the orbit from positions (JSON section "orbit.fit").
struct OrbitFitConfig {
    bool        estimateSunlight{ true };       ///< The pressure of the sunlight is an unknown too.
    std::string variance{ "a_posteriori" };     ///< "a_posteriori" | "a_priori"
    std::string outliers{ "report" };           ///< "report" | "remove"
    double      significance{ 0.001 };          ///< Chance that good data have any suspicious position.
};

/// @brief Planetary equations of Lagrange (JSON section "orbit.lagrange").
struct OrbitLagrangeConfig {
    bool compare{ true };               ///< Compute the numerical orbit with the same forces and its mean elements.
};

/// @brief Times of the output (JSON section "orbit.interval").
struct OrbitIntervalConfig {
    std::string start{};                ///< Local date and time, empty = the epoch of the orbit.
    double      hours{ 24.0 };
    double      stepMinutes{ 2.0 };     ///< Tasks "orbit" and "lagrange".
};

/**
 * @brief Settings of loki_orbit (JSON section "orbit").
 */
struct OrbitConfig {
    /// "orbit" = positions, track on the Earth, influence of forces | "passes" = passes over a place |
    /// "elements" = conversion between elements and position with velocity | "fit" = orbit from positions |
    /// "lagrange" = slow changes of the mean elements by the equations of Lagrange
    std::string         task{ "orbit" };
    /// Content of the file: "tle" = two-line elements | "elements" | "state" = position and velocity
    std::string         source{ "tle" };
    std::string         file{};                 ///< One or more orbits, relative to INPUT/.
    std::string         delimiter{ ";" };
    std::string         satellite{};            ///< Name or catalogue number; empty = the first one, for passes all.
    std::string         epochScale{ "utc" };    ///< "utc" | "ut1" | "tai" | "tt" | "gps" | "local", not for "tle".
    std::string         frame{ "gcrs" };        ///< "gcrs" | "ecef", source "state" and task "fit".
    std::string         anomaly{ "mean" };      ///< "mean" | "true" | "eccentric", source "elements".
    std::string         timeZone{ "CET" };      ///< As sky.time_zone.
    OrbitForcesConfig   forces{};
    OrbitFitConfig      fit{};
    OrbitLagrangeConfig lagrange{};
    OrbitIntervalConfig interval{};
    SkySiteConfig       site{};
    double              minElevationDeg{ 10.0 };    ///< Of a pass (JSON "orbit.min_elevation_deg").
};

/**
 * @brief Complete configuration of loki_orbit.
 */
struct OrbitAppConfig : AppConfig {
    OrbitConfig orbit;
};

} // namespace loki
