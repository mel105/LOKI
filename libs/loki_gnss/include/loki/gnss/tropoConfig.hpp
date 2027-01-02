#pragma once

#include <loki/gnss/gnssConfig.hpp>

#include <optional>
#include <string>
#include <vector>

namespace loki {

/**
 * @brief Actual pressure and temperature (tropo.meteo).
 */
struct TropoMeteoConfig {
    std::string file             {};        ///< CSV file; empty = no water vapour is computed.
    double      antennaAboveM    {0.0};     ///< Height of the antenna over the place of the pressure [m].
};

/**
 * @brief Profile of the weather model ERA5 over the station (tropo.era5).
 */
struct TropoEra5Config {
    bool                  enabled{true};    ///< Use a given or downloaded profile.
    std::string           file   {};        ///< CSV file; empty = looked up in the folder of downloaded data.
    std::optional<double> geoidM {};        ///< Geoid over the ellipsoid [m]; empty = coarse grid of GPT3.
};

/**
 * @brief Configuration of the program loki_tropo (section "tropo").
 */
struct TropoConfig {
    double intervalMin     {60.0};          ///< Length of one mean value [min].
    bool   gradients       {true};          ///< Estimate horizontal gradients.
    double zenithNoiseMm   {5.0};           ///< Expected change of the zenith delay [mm/sqrt(h)].
    double gradientNoiseMm {0.05};          ///< Expected change of a gradient [mm/sqrt(h)].
    TropoMeteoConfig         meteo{};
    TropoEra5Config          era5{};
    std::vector<std::string> referenceFiles{};  ///< SINEX_TRO files to compare with; empty = looked up.
};

/**
 * @brief Complete configuration of loki_tropo; the section "gnss" is the same as in loki_gnss.
 */
struct TropoAppConfig : GnssAppConfig {
    TropoConfig tropo;
};

} // namespace loki
