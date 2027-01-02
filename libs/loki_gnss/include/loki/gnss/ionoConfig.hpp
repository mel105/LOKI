#pragma once

#include <loki/gnss/gnssConfig.hpp>

#include <string>
#include <vector>

namespace loki {

/**
 * @brief Settings of the task "map" of loki_iono (section "iono.map").
 */
struct IonoMapConfig {
    std::vector<std::string> stations{};    ///< Names with 9 characters (or 4, then they are looked up on the server).
    std::vector<std::string> obsFiles{};    ///< OBS files instead of the stations.
    double southDeg{35.0}, northDeg{65.0};  ///< Area of the map, geocentric latitude [deg].
    double westDeg{-10.0}, eastDeg{35.0};   ///< [deg]
    double latStepDeg{1.0}, lonStepDeg{1.0};
    double stepMin{60.0};                   ///< Time between two maps [min].
    std::string method{"kriging"};          ///< "idw", "tps" or "kriging".
    double idwPower{2.0};                   ///< Weight = 1 / distance^power.
    int idwPoints{10};                      ///< Nearest points used by IDW.
    std::string filter{"robust"};           ///< Extreme values: "robust", "quantile" (the outer 2 x 2.5 %) or "none".
    double maxDistanceKm{500.0};            ///< Farther from all points the map is empty [km].
};

/**
 * @brief Configuration of the program loki_iono (section "iono").
 */
struct IonoConfig {
    std::string task{"station"};            ///< "station" = TEC over one station, "map" = map from several stations.
    double shellHeightKm{450.0};            ///< Height of the thin layer where a signal crosses the ionosphere [km].
    std::string mapping {"mslm"};           ///< "mslm" = as CODE, "slm" = plain thin layer.
    std::string receiverBias{"estimate"};   ///< "estimate" = from the data, "maps" = from the header of IONEX.
    double sampleS      {300.0};            ///< Step of the results of each satellite, and the window of ROTI [s].
    double nodeMin      {30.0};             ///< Step of the vertical TEC over the station [min].
    double minArcMin    {30.0};             ///< Shorter parts without an interruption are not used [min].
    double rotiLimit    {0.5};              ///< A larger ROTI is a disturbed ionosphere [TECU/min].
    std::vector<std::string> ionexFiles{};  ///< Maps to compare with, one file a day; empty = looked up.
    IonoMapConfig map;
};

/**
 * @brief Complete configuration of loki_iono; the section "gnss" is the same as in loki_gnss.
 */
struct IonoAppConfig : GnssAppConfig {
    IonoConfig iono;
};

} // namespace loki
