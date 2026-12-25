#pragma once

#include "loki/core/config.hpp"

#include <string>
#include <vector>

namespace loki {

// -- GeodesyConfig sub-configs (outside struct -- GCC 13 aggregate-init rule) -

struct GeodesyEnuOriginConfig {
    double lat{ 0.0 };   ///< ENU origin latitude [deg]
    double lon{ 0.0 };   ///< ENU origin longitude [deg]
    double h  { 0.0 };   ///< ENU origin height [m]
};


/// Settings of loki_geodesy (JSON section "geodesy").
struct GeodesyConfig {
    std::string            ellipsoid{ "WGS84" };  ///< Ellipsoid model name
    std::string            distanceMethod{ "vincenty" }; ///< "vincenty" | "haversine"
    GeodesyEnuOriginConfig enuOrigin{};
    GeodesyInputConfig     input{};
};

// -----------------------------------------------------------------------------
//  GeodesyPlotConfig
// -----------------------------------------------------------------------------

/**
 * @brief Plot flags of the geodesy pipeline (JSON section "plots").
 */
struct GeodesyPlotConfig {
    bool geodDistanceBar     {true};  ///< Bar chart of geodesic distances.
};

// -----------------------------------------------------------------------------
//  GeodesyAppConfig
// -----------------------------------------------------------------------------

/**
 * @brief Complete configuration of the geodesy program.
 *
 * Shared sections (workspace, input, output, plots, stats) come from the
 * base struct; GeodesyConfigLoader fills the geodesy sections.
 */
struct GeodesyAppConfig : AppConfig {
    GeodesyConfig     geodesy;
    GeodesyPlotConfig geodesyPlots;
};

} // namespace loki
