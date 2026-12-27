#pragma once

#include "loki/core/config.hpp"

#include <array>
#include <string>

namespace loki {

/**
 * @brief File with points in one of the two systems (JSON "source" and "target").
 *
 * Points of the 2D models are plane coordinates; their coordSystem, ellipsoid and angleUnit
 * have no meaning.
 */
struct HelmertSystemConfig {
    std::string        ellipsoid{ "WGS84" };  ///< Of geodetic coordinates
    std::string        lengthUnit{ "m" };     ///< Of the accuracy: "m" | "cm" | "mm"
    std::string        angleUnit{ "deg" };    ///< Of the accuracy: "deg" | "arcsec" | "length"
    GeodesyInputConfig input{};               ///< coordSystem is "ecef" or "geod"
};

/**
 * @brief Settings of loki_helmert (JSON section "helmert").
 */
struct HelmertConfig {
    std::string model{ "similarity_3d" };  ///< or "congruent_2d", "similarity_2d", "affine_2d"
    HelmertSystemConfig source{};
    HelmertSystemConfig target{};
    /// Estimated parameters TX, TY, TZ, RX, RY, RZ, scale; the others are zero.
    /// Only for the model "similarity_3d".
    std::array<bool, 7> estimated{ true, true, true, true, true, true, true };
    std::string rotationConvention{ "position_vector" };  ///< or "coordinate_frame"
    /// Axes of the 2D target for the plots: "en" = east, north | "yx" = west, south (S-JTSK).
    std::string planeAxes{ "en" };
    std::string variance{ "a_posteriori" };   ///< "a_posteriori" | "a_priori"
    std::string outliers{ "report" };         ///< "report" | "remove"
    double      significance{ 0.001 };        ///< Of the test of a point, in (0, 1)
};

/**
 * @brief Complete configuration of loki_helmert.
 */
struct HelmertAppConfig : AppConfig {
    HelmertConfig helmert;
};

} // namespace loki
