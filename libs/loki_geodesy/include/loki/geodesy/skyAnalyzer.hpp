#pragma once

#include <loki/geodesy/skyConfig.hpp>
#include <loki/geodesy/skyLoader.hpp>
#include <loki/geodesy/sunDay.hpp>

#include <string>
#include <vector>

namespace loki::geodesy {

/// @brief Position of the Sun at one place and time.
struct SunReport {
    SunCoordinates coordinates;
    SunInSky       sky;
    double         seenElevation{0.0};      ///< With refraction [rad], NaN under the horizon.
    double         azimuthRate{0.0};        ///< Change of the azimuth in one second of time [rad/s].
    double         elevationRate{0.0};      ///< The same for the elevation [rad/s].
};

/// @brief Point of a line in the diagram of the paths of the Sun.
struct SunPathPoint {
    std::string line;                       ///< "21 Jun" or "12 h".
    bool        hour{false};                ///< Line of one hour through the whole year.
    double      azimuth{0.0};               ///< [rad]
    double      elevation{0.0};             ///< With refraction [rad].
};

/// @brief Result of the task "daylight".
struct DaylightResult {
    std::vector<SunDay>       days;
    std::vector<SkyTime>      seasons;      ///< Beginnings of the seasons between the dates.
    std::vector<SunPathPoint> paths;        ///< For the year of the first day, in standard time.
};

/**
 * @brief Program loki_sky: time scales, positions of the Sun, sunrise and sunset,
 *        measurements of the Sun.
 *
 * Each run function computes one task and writes its protocol and CSV tables.
 */
class SkyAnalyzer {
public:

    /// @brief Keeps the configuration; the output directories are used by the run functions.
    explicit SkyAnalyzer(const SkyAppConfig& cfg);

    /// @brief Runs the task of the configuration.
    void run() const;

    /// @brief Task "time": writes the times in all scales.
    void runTimes(const std::vector<SkyTime>& times) const;

    /// @brief Task "sun".
    std::vector<SunReport> runSun(const std::vector<SunRequest>& requests) const;

    /// @brief Task "daylight".
    DaylightResult runDaylight() const;

    /// @brief Task "azimuth": azimuth of a target from sights of the Sun.
    TargetAzimuth runAzimuth(const std::vector<SunSight>& sights) const;

    /// @brief Task "position": latitude and longitude from elevations of the Sun.
    SunFix runPosition(const std::vector<SunSight>& sights) const;

    /// @brief Positions of the Sun without writing files.
    [[nodiscard]] std::vector<SunReport> positions(const std::vector<SunRequest>& requests) const;

    /// @brief Days of the config without writing files.
    [[nodiscard]] DaylightResult daylight() const;

private:
    SkyAppConfig m_cfg;
    TimeZone     m_zone;

    [[nodiscard]] std::string _dataset(const std::string& file) const;

    void _writeTimes   (const std::vector<SkyTime>& times) const;
    void _writeSun     (const std::vector<SunRequest>& requests, const std::vector<SunReport>& r) const;
    void _writeDaylight(const DaylightResult& r) const;
    void _writeAzimuth (const std::vector<SunSight>& sights, const TargetAzimuth& r) const;
    void _writePosition(const std::vector<SunSight>& sights, const SunFix& r) const;
};

} // namespace loki::geodesy
