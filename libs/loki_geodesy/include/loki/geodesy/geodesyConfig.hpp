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



struct GeodesyConfig {
    std::string            task{ "transform" };   ///< "transform" | "distance" | "monte_carlo"
    std::string            outputSystem{ "geod" };///< Output coordinate system
    std::string            ellipsoid{ "WGS84" };  ///< Ellipsoid model name
    std::string            refBody{ "ellipsoid" };///< "ellipsoid" | "sphere"
    std::string            distanceMethod{ "vincenty" }; ///< "vincenty" | "haversine"
    int                    mcSamples{ 1000 };     ///< Monte Carlo sample count
    double                 mcTolerance{ 0.05 };   ///< MC relative tolerance
    double                 confidenceLevel{ 0.95 };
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
    bool geodCovariancePanel {true};  ///< Monte Carlo covariance panel per point.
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
