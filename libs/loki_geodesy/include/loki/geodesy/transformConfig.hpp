#pragma once

#include "loki/core/config.hpp"
#include "loki/geodesy/geodesyConfig.hpp"

#include <cstdint>
#include <string>

namespace loki {

/**
 * @brief Settings of loki_transform (JSON section "transform").
 *
 * The units belong only to the accuracy columns of the input file. Coordinates
 * are always in metres and degrees.
 */
struct TransformConfig {
    std::string            outputSystem{ "geod" };   ///< "ecef" | "geod" | "sphere" | "enu"
    std::string            ellipsoid{ "WGS84" };     ///< Ellipsoid model name
    std::string            refBody{ "ellipsoid" };   ///< ENU origin: "ellipsoid" | "sphere"
    std::string            lengthUnit{ "m" };        ///< "m" | "cm" | "mm"
    std::string            angleUnit{ "deg" };       ///< "deg" | "arcsec" | "length"
    double                 confidenceLevel{ 0.95 };  ///< Of the error ellipses, in (0, 1)
    int                    mcPoints{ 4 };            ///< The first points that are simulated
    int                    mcSamples{ 5000 };        ///< Simulated coordinates of each point
    std::uint32_t          mcSeed{ 42 };             ///< Same seed gives the same simulation
    double                 mcSignificance{ 0.001 };  ///< Significance level of the simulation tests
    GeodesyEnuOriginConfig enuOrigin{};
    GeodesyInputConfig     input{};
};

/**
 * @brief Complete configuration of loki_transform.
 */
struct TransformAppConfig : AppConfig {
    TransformConfig transform;
};

} // namespace loki
