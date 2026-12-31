#pragma once

#include "loki/core/config.hpp"

#include <string>

namespace loki {

/// @brief One input file of loki_network.
struct NetworkFileConfig {
    std::string file{};                 ///< Relative to INPUT/.
    std::string delimiter{ ";" };
};

/**
 * @brief Settings of loki_network (JSON section "network").
 */
struct NetworkConfig {
    NetworkFileConfig points{};         ///< name; height [m]; sigma [mm]; X; Y [m]
    NetworkFileConfig observations{};   ///< from; to; height difference [m]; weight column
    /// Meaning of the weight column: "length" [km] | "setups" | "sigma" [mm]
    std::string weights{ "length" };
    double      unitSigmaMm{ 1.0 };     ///< Of 1 km or of one setup of the instrument.
    double      closureLimit{ 2.5 };    ///< Allowed closure in its standard deviations.
    /// Axes of the plan coordinates: "en" = east, north | "yx" = west, south (S-JTSK).
    std::string planeAxes{ "en" };
    std::string variance{ "a_posteriori" };   ///< "a_posteriori" | "a_priori"
    std::string outliers{ "report" };         ///< "report" | "remove"
    double      significance{ 0.001 };        ///< Of the test of a measurement, in (0, 1)
};

/**
 * @brief Complete configuration of loki_network.
 */
struct NetworkAppConfig : AppConfig {
    NetworkConfig network;
};

} // namespace loki
