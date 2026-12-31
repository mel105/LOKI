#pragma once

#include "loki/core/config.hpp"

#include <string>
#include <vector>

namespace loki {

/// @brief File with the coordinates of one epoch.
struct DeformationFileConfig {
    std::string file{};                 ///< Relative to INPUT/ or to the CSV output of a network.
    std::string delimiter{ ";" };
};

/// @brief Settings of the task "load" (JSON section "deformation.load").
struct CrustLoadConfig {
    std::string file{};                 ///< Areas under the load, relative to INPUT/.
    std::string pointsFile{};           ///< Points where the movement is wanted, empty = only the map.
    std::string crustFile{};            ///< Own upper layers of the Earth, empty = PREM.
    std::string delimiter{ ";" };       ///< Of all three files.
    /// "plane" (axes by plane_axes) | "geodetic" (latitude, longitude)
    std::string coordinates{ "plane" };
    double      density{ 1000.0 };      ///< Of the load [kg/m^3], unless it is in the file.
    int         mapPoints{ 61 };        ///< Along the longer side of the map, in [5, 500].
    double      mapMargin{ 1.0 };       ///< Around the loads, share of their extent, in [0, 20].
};

/**
 * @brief Settings of loki_deformation (JSON section "deformation").
 */
struct DeformationConfig {
    /// "epochs" = movements between two epochs | "load" = movement by a load on the surface
    std::string task{ "epochs" };
    CrustLoadConfig load{};
    DeformationFileConfig epoch1{};
    DeformationFileConfig epoch2{};
    /// Axes of the coordinates: "en" = east, north | "yx" = west, south (S-JTSK).
    std::string planeAxes{ "en" };
    /// Difference of the two systems: "given" (none) | "shift" | "rigid" | "similarity"
    std::string datum{ "given" };
    std::vector<std::string> referencePoints{};   ///< Points that may be stable, empty = all.
    double significance{ 0.01 };        ///< Of the tests, in (0, 1).
    double power{ 0.8 };                ///< Of finding the smallest detectable movement, in (0, 1).
    double confidenceLevel{ 0.95 };     ///< Of the error ellipses, in (0, 1).
    /// Redundancy from which the accuracy was estimated; 0 = known, or taken from the networks.
    int    degreesOfFreedom{ 0 };
    double minTriangleAngleDeg{ 10.0 }; ///< Narrower triangles are left out, in [0, 60).
};

/**
 * @brief Complete configuration of loki_deformation.
 */
struct DeformationAppConfig : AppConfig {
    DeformationConfig deformation;
};

} // namespace loki
