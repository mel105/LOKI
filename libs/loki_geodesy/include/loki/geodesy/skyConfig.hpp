#pragma once

#include "loki/core/config.hpp"

#include <string>

namespace loki {

/// @brief Place of the observer (JSON section "sky.site").
struct SkySiteConfig {
    std::string name{ "site" };         ///< Also a part of the names of the output files.
    double      lat{ 0.0 };             ///< Geodetic latitude [deg].
    double      lon{ 0.0 };             ///< East positive [deg].
    double      h{ 0.0 };               ///< Height [m].
};

/// @brief Air at the observer (JSON section "sky.atmosphere").
struct SkyAtmosphereConfig {
    double pressureHpa{ 0.0 };          ///< 0 = standard pressure at the height of the place.
    double temperatureC{ 10.0 };
    double humidity{ 0.5 };             ///< Relative, in [0, 1].
};

/// @brief Settings of the task "time" (JSON section "sky.time").
struct SkyTimeConfig {
    std::string file{};                 ///< Times, one in a line, relative to INPUT/.
    std::string delimiter{ ";" };
    /// "calendar" | "jd" | "mjd" | "gps_week" (week; second of the week)
    std::string format{ "calendar" };
    /// "local" (sky.time_zone) | "utc" | "ut1" | "tai" | "tt" | "gps"
    std::string scale{ "utc" };
};

/// @brief Settings of the task "sun" (JSON section "sky.sun").
struct SkySunConfig {
    std::string file{};                 ///< Places and times, empty = the site and the interval below.
    std::string delimiter{ ";" };
    std::string start{};                ///< Local date and time.
    std::string end{};
    double      stepMinutes{ 10.0 };
};

/// @brief Settings of the task "daylight" (JSON section "sky.daylight").
struct SkyDaylightConfig {
    std::string start{};                ///< First local date.
    std::string end{};                  ///< Last local date.
    double      horizonDeg{ 0.0 };      ///< Elevation of the real horizon, in [-3, 45].
};

/**
 * @brief Settings of loki_sky (JSON section "sky").
 */
struct SkyConfig {
    /// "time" = time scales | "sun" = position of the Sun | "daylight" = sunrise, sunset, length of days
    std::string         task{ "daylight" };
    std::string         timeZone{ "CET" };  ///< "UTC" | "WET" | "CET" | "EET" | a difference like "+05:30"
    std::string         ut1{ "table" };     ///< "table" of the IERS | "value" = dut1S
    double              dut1S{ 0.0 };       ///< UT1 - UTC [s].
    SkySiteConfig       site{};
    SkyAtmosphereConfig atmosphere{};
    SkyTimeConfig       time{};
    SkySunConfig        sun{};
    SkyDaylightConfig   daylight{};
};

/**
 * @brief Complete configuration of loki_sky.
 */
struct SkyAppConfig : AppConfig {
    SkyConfig sky;
};

} // namespace loki
