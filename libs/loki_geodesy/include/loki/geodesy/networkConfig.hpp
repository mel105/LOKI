#pragma once

#include "loki/core/config.hpp"

#include <string>

namespace loki {

/// @brief One input file of loki_network.
struct NetworkFileConfig {
    std::string file{};                 ///< Relative to INPUT/.
    std::string delimiter{ ";" };
};

/**
 * @brief Settings of horizontal networks (JSON section "network.horizontal").
 */
struct HorizontalNetworkConfig {
    /// Unit of angles in the files: "gon" (accuracy in mgon) | "deg" (accuracy in arcsec)
    std::string angleUnit{ "gon" };
    double      directionSigma{ 1.0 };      ///< Of directions, angles and bearings without their own.
    double      distanceSigmaMm{ 2.0 };     ///< Constant part, of distances without their own.
    double      distanceSigmaPpm{ 2.0 };    ///< Part that grows with the distance [mm / km].
    std::string datum{ "known" };           ///< "known" points | "free" network
    bool        estimateScale{ false };     ///< Common scale of the distances.
    double      confidenceLevel{ 0.95 };    ///< Of the error ellipses, in (0, 1).
    double      power{ 0.8 };               ///< Of finding the smallest detectable error, in (0, 1).
};

/**
 * @brief Settings of networks in space (JSON section "network.spatial").
 */
struct SpatialNetworkConfig : HorizontalNetworkConfig {
    /// Coordinates of the points: "local" E, N, height | "ecef" | "geod" | "utm" | "jtsk"
    std::string coordinates{ "local" };
    int         utmZone{ 33 };                  ///< 1 - 60, northern hemisphere; negative = southern.
    std::string jtsk{ "sk" };                   ///< "sk" | "sk_jtsk03" | "cz"
    /// Heights of geod, utm and jtsk: "ellipsoidal" | "bpv_sk" | "bpv_cz" | "evrf2007_sk"
    std::string heights{ "ellipsoidal" };
    double      zenithSigma{ 1.5 };             ///< Of zenith angles without their own.
    double      heightSigmaMm{ 1.0 };           ///< Of height differences without their own.
    double      refraction{ 0.13 };             ///< Coefficient of refraction.
    bool        estimateRefraction{ false };    ///< One common coefficient from the zenith angles.
};

/**
 * @brief Settings of loki_network (JSON section "network").
 *
 * The keys weights, unitSigmaMm and closureLimit are only for levelling.
 */
struct NetworkConfig {
    std::string type{ "levelling" };    ///< "levelling" | "horizontal" | "spatial"
    /// "adjust" | "plan" = expected accuracy from approximate coordinates, not for levelling
    std::string task{ "adjust" };
    NetworkFileConfig points{};
    NetworkFileConfig observations{};
    HorizontalNetworkConfig horizontal{};
    SpatialNetworkConfig spatial{};
    /// Meaning of the weight column: "length" [km] | "setups" | "sigma" [mm]
    std::string weights{ "length" };
    double      unitSigmaMm{ 1.0 };     ///< Of 1 km or of one setup of the instrument.
    double      closureLimit{ 2.5 };    ///< Allowed closure in its standard deviations.
    /// Axes of the plan coordinates: "en" = east, north | "yx" = west, south (S-JTSK).
    std::string planeAxes{ "en" };
    std::string variance{ "a_posteriori" };   ///< "a_posteriori" | "a_priori"
    std::string outliers{ "report" };         ///< "report" | "remove"
    double      significance{ 0.001 };        ///< Of the test of a measurement, in (0, 1)

    /// @brief True when the values of the measurements are not known yet.
    [[nodiscard]] bool isPlan() const { return task == "plan"; }
};

/**
 * @brief Complete configuration of loki_network.
 */
struct NetworkAppConfig : AppConfig {
    NetworkConfig network;
};

} // namespace loki
