#pragma once

#include <loki/gnss/gnssConfig.hpp>

#include <string>
#include <vector>

namespace loki {

/**
 * @brief Configuration of the program loki_iono (section "iono").
 */
struct IonoConfig {
    double shellHeightKm{450.0};            ///< Height of the thin layer where a signal crosses the ionosphere [km].
    std::string mapping {"mslm"};           ///< "mslm" = as CODE, "slm" = plain thin layer.
    std::string receiverBias{"estimate"};   ///< "estimate" = from the data, "maps" = from the header of IONEX.
    double sampleS      {300.0};            ///< Step of the results of each satellite, and the window of ROTI [s].
    double nodeMin      {30.0};             ///< Step of the vertical TEC over the station [min].
    double minArcMin    {30.0};             ///< Shorter parts without an interruption are not used [min].
    double rotiLimit    {0.5};              ///< A larger ROTI is a disturbed ionosphere [TECU/min].
    std::vector<std::string> ionexFiles{};  ///< Maps to compare with, one file a day; empty = looked up.
};

/**
 * @brief Complete configuration of loki_iono; the section "gnss" is the same as in loki_gnss.
 */
struct IonoAppConfig : GnssAppConfig {
    IonoConfig iono;
};

} // namespace loki
