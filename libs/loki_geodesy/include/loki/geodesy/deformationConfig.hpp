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

/// @brief Settings of the task "mining" (JSON section "deformation.mining").
struct MiningConfig {
    std::string file{};                 ///< Mined panels, relative to INPUT/.
    std::string pointsFile{};           ///< Points where the deformation is wanted, empty = only the map.
    std::string delimiter{ ";" };       ///< Of both files.
    double      subsidenceFactor{ 0.8 };    ///< Largest subsidence / thickness, unless it is in the file.
    double      tanBeta{ 2.0 };         ///< Tangent of the angle of main influences.
    double      horizontalFactor{ 0.4 };    ///< Horizontal movement / (radius of influences * tilt).
    double      timeRate{ 0.0 };        ///< Knothe's coefficient c [1/year], 0 = at once.
    std::vector<std::string> dates{};   ///< Of the maps before the final state, "2027-06-30" or "2027.5".
    int         mapPoints{ 61 };        ///< Along the longer side of the map, in [5, 500].
    double      mapMargin{ 1.2 };       ///< Around the panels, in radii of influences, in [0, 10].
};

/// @brief Settings of the task "plate" (JSON section "deformation.plate").
struct PlateConfig {
    std::string file{};                 ///< Stations with velocities, relative to INPUT/.
    std::string delimiter{ ";" };
    double      velocitySigmaMm{ 0.5 }; ///< Accuracy of a velocity [mm/yr], unless it is in the file.
    double      addedSigmaMm{ 0.0 };    ///< Added to all accuracies as another error [mm/yr].
    bool        originRate{ false };    ///< Estimate a common velocity of the origin of the frame.
    std::string variance{ "a_posteriori" };     ///< "a_posteriori" | "a_priori"
    std::string outliers{ "report" };   ///< "report" | "remove" stations that move differently.
    std::vector<std::string> excludedStations{};    ///< Only compared with the model.
};

/// @brief Settings of the task "tide" (JSON section "deformation.tide").
struct TideConfig {
    std::string file{};                 ///< Points, relative to INPUT/.
    std::string delimiter{ ";" };
    std::string oceanFile{};            ///< Ocean loading in the format BLQ, empty = without the ocean.
    std::string timeZone{ "UTC" };      ///< Of start and of the results.
    std::string start{};                ///< "2027-01-15 00:00"
    double      days{ 30.0 };           ///< In (0, 400].
    double      stepMinutes{ 30.0 };
    /// "include" = as the IERS Conventions | "remove" = without the part that never changes
    std::string permanent{ "include" };
};

/**
 * @brief Settings of loki_deformation (JSON section "deformation").
 */
struct DeformationConfig {
    /// "epochs" = movements between two epochs | "load" = movement by a load on the surface |
    /// "mining" = subsidence over mined panels | "plate" = rotation of tectonic plates |
    /// "tide" = movement by the Moon and the Sun
    std::string task{ "epochs" };
    CrustLoadConfig load{};
    MiningConfig mining{};
    PlateConfig plate{};
    TideConfig tide{};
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
