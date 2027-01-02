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
 * @brief Delays over an area from a network of stations and ERA5 (tropo.combine).
 */
struct TropoCombineConfig {
    double northDeg{52.0}, westDeg{11.0}, southDeg{47.0}, eastDeg{23.0};   ///< Area of the weather model and the map.
    std::string              variant      {"C"};    ///< A to F, see CombineVariant.
    double                   mapStepDeg   {0.25};   ///< Distance of points of the map.
    double                   mapIntervalH {3.0};    ///< Time between two maps.
    std::optional<double>    mapHeightM   {};       ///< Height of the map over the sea level; empty = terrain of ERA5.
    std::string              networkFile  {};       ///< SINEX_TRO 2.00; empty = the weekly file of EUREF is looked up.
    std::string              era5File     {};       ///< GRIB with pressure levels; empty = looked up.
    std::string              terrainFile  {};       ///< GRIB with the geopotential of the ground; empty = looked up.
    std::string              pointsFile   {};       ///< CSV with name, lat_deg, lon_deg, height_m; empty = no points.
    std::vector<std::string> exclude      {};       ///< Stations that are not used.
};

/**
 * @brief Configuration of the program loki_tropo (section "tropo").
 */
struct TropoConfig {
    std::string task       {"station"};     ///< "station" = one station by PPP, "combine" = area from a network and ERA5.
    double intervalMin     {60.0};          ///< Length of one mean value [min].
    bool   gradients       {true};          ///< Estimate horizontal gradients.
    double zenithNoiseMm   {5.0};           ///< Expected change of the zenith delay [mm/sqrt(h)].
    double gradientNoiseMm {0.05};          ///< Expected change of a gradient [mm/sqrt(h)].
    TropoMeteoConfig         meteo{};
    TropoEra5Config          era5{};
    TropoCombineConfig       combine{};
    std::vector<std::string> referenceFiles{};  ///< SINEX_TRO files to compare with; empty = looked up.
};

/**
 * @brief Complete configuration of loki_tropo; the section "gnss" is the same as in loki_gnss.
 */
struct TropoAppConfig : GnssAppConfig {
    TropoConfig tropo;
};

} // namespace loki
