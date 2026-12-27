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


/**
 * @brief Settings of loki_geodesy (JSON section "geodesy").
 *
 * The units belong only to the accuracy columns of the input file. Coordinates
 * and distances are always in metres, angles in degrees.
 */
struct GeodesyConfig {
    std::string            task{ "inverse" };     ///< "inverse" | "direct" | "line" | "polygon"
    std::string            ellipsoid{ "WGS84" };  ///< Ellipsoid model name
    std::string            distanceMethod{ "karney" }; ///< "karney" | "haversine"
    std::string            lengthUnit{ "m" };     ///< "m" | "cm" | "mm"
    std::string            angleUnit{ "deg" };    ///< "deg" | "arcsec" | "length"
    double                 confidenceLevel{ 0.95 };  ///< Of the error ellipses, in (0, 1)
    int                    linePoints{ 101 };     ///< Task "line": points of a line with its ends
    /// Task "polygon": map to compare the area with, "none" | "utm" | "laea" | "jtsk_sk" |
    /// "jtsk_sk03" | "jtsk_cz".
    std::string            polygonPlane{ "none" };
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
