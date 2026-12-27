#pragma once

#include "loki/core/config.hpp"
#include "loki/geodesy/geodesyConfig.hpp"

#include <cstdint>
#include <string>

namespace loki {

/// Change of the reference frame (JSON "frame"). "none" in both = the frame does not change.
struct TransformFrameConfig {
    std::string input{ "none" };         ///< e.g. "ITRF2020"
    std::string output{ "none" };        ///< e.g. "ETRF2000"
    double      epoch{ 0.0 };            ///< Epoch of the input coordinates, decimal year
    double      outputEpoch{ 0.0 };      ///< Epoch of the results; 0 = the same epoch
};

/// UTM zone (JSON "utm").
struct TransformUtmConfig {
    int         zone{ 0 };               ///< 1 - 60; 0 = zone and hemisphere of the first point
    std::string hemisphere{ "north" };   ///< "north" | "south", used with a given zone
};

/// Lambert azimuthal equal-area (JSON "laea"), default ETRS89-LAEA Europe, EPSG:3035.
struct TransformLaeaConfig {
    double lat0{ 52.0 };                 ///< [deg]
    double lon0{ 10.0 };                 ///< [deg]
    double falseEasting{ 4321000.0 };    ///< [m]
    double falseNorthing{ 3210000.0 };   ///< [m]
};

/// Lambert conformal conic (JSON "lcc"), default ETRS89-LCC Europe, EPSG:3034.
struct TransformLccConfig {
    double lat1{ 35.0 };                 ///< First standard parallel [deg]
    double lat2{ 65.0 };                 ///< Second standard parallel [deg]
    double lat0{ 52.0 };                 ///< [deg]
    double lon0{ 10.0 };                 ///< [deg]
    double falseEasting{ 4000000.0 };    ///< [m]
    double falseNorthing{ 2800000.0 };   ///< [m]
};

/// S-JTSK (JSON "jtsk"), used when a system is "jtsk".
struct TransformJtskConfig {
    std::string realisation{ "sk" };     ///< "sk" | "sk_jtsk03" | "cz"
    std::string axes{ "yx" };            ///< "yx" = Y, X positive | "en" = easting, northing (EPSG:5514)
};

/// Third coordinate of geod and the maps (JSON "height").
struct TransformHeightConfig {
    std::string input{ "ellipsoidal" };  ///< "ellipsoidal" | "bpv_sk" | "bpv_cz" | "evrf2007_sk"
    std::string output{ "ellipsoidal" }; ///< The same choices
};

/**
 * @brief Settings of loki_transform (JSON section "transform").
 *
 * The units belong only to the accuracy columns of the input file. Coordinates
 * are always in metres and degrees.
 */
struct TransformConfig {
    std::string            outputSystem{ "geod" };   ///< "ecef" | "geod" | "sphere" | "enu" | "utm" | "laea" | "lcc" | "jtsk"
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
    TransformFrameConfig   frame{};
    TransformUtmConfig     utm{};
    TransformLaeaConfig    laea{};
    TransformLccConfig     lcc{};
    TransformJtskConfig    jtsk{};
    TransformHeightConfig  height{};
    GeodesyInputConfig     input{};
};

/**
 * @brief Complete configuration of loki_transform.
 */
struct TransformAppConfig : AppConfig {
    TransformConfig transform;
};

} // namespace loki
