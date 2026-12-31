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

/**
 * @brief Settings of loki_deformation (JSON section "deformation").
 */
struct DeformationConfig {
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
