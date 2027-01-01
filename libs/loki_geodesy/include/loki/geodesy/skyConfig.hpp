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

/// @brief Settings of the tasks "azimuth" and "position" (JSON section "sky.sights").
struct SkySightsConfig {
    std::string file{};                     ///< Measurements of the Sun, relative to INPUT/.
    std::string delimiter{ ";" };
    std::string angleUnit{ "gon" };         ///< "gon" | "deg" | "dms" (degrees minutes seconds)
    std::string vertical{ "zenith" };       ///< "zenith" | "elevation", readings of the task "position"
    double      clockCorrectionS{ 0.0 };    ///< Added to the times [s].
    double      sigmaReadingArcsec{ 10.0 }; ///< One reading with the pointing.
    double      sigmaTimeS{ 0.3 };          ///< Random error of one time.
    double      sigmaClockS{ 0.3 };         ///< Error of the correction of the watch.
    double      sigmaLevelArcsec{ 5.0 };    ///< Tilt of the vertical axis.
    double      sigmaInstrumentArcsec{ 20.0 };  ///< Axes and vertical index, only when one face is measured.
    double      sigmaSiteM{ 10.0 };         ///< Position of the place, task "azimuth".
    double      refractionError{ 0.02 };    ///< Share of the refraction, task "position".
    double      significance{ 0.01 };       ///< Of the tests for gross errors.
};

/**
 * @brief Settings of loki_sky (JSON section "sky").
 */
struct SkyConfig {
    /// "time" = time scales | "sun" = position of the Sun | "daylight" = sunrise, sunset, length of days |
    /// "azimuth" = azimuth of a target from the Sun | "position" = latitude and longitude from the Sun
    std::string         task{ "daylight" };
    std::string         timeZone{ "CET" };  ///< "UTC" | "WET" | "CET" | "EET" | a difference like "+05:30"
    std::string         ut1{ "table" };     ///< "table" of the IERS | "value" = dut1S
    double              dut1S{ 0.0 };       ///< UT1 - UTC [s].
    SkySiteConfig       site{};
    SkyAtmosphereConfig atmosphere{};
    SkyTimeConfig       time{};
    SkySunConfig        sun{};
    SkyDaylightConfig   daylight{};
    SkySightsConfig     sights{};
};

/**
 * @brief Complete configuration of loki_sky.
 */
struct SkyAppConfig : AppConfig {
    SkyConfig sky;
};

} // namespace loki
