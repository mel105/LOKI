#pragma once

#include <Eigen/Dense>

#include <string>
#include <vector>

namespace loki::geodesy {

/// @brief Parameters of the rock mass in the theory of Knothe and Budryk.
struct KnotheParameters {
    double tanBeta{2.0};            ///< Tangent of the angle of main influences.
    double horizontalFactor{0.4};   ///< Horizontal movement / (radius of influences * tilt).
    double timeRate{0.0};           ///< Knothe's coefficient c [1/year], 0 = the surface sinks at once.
};

/// @brief Mined part of a horizontal seam.
struct MinedPanel {
    std::string                  name;
    std::vector<Eigen::Vector2d> vertices;  ///< [m]; the face starts at the side from the first to the second one.
    double                       thickness{0.0};        ///< [m]
    double                       depth{0.0};            ///< [m]
    double                       factor{0.8};           ///< Largest subsidence / thickness.
    double                       start{0.0};            ///< Of mining [year].
    double                       end{0.0};              ///< Of mining [year]; equal to start = at once.
};

/// @brief Small part of a panel mined at one time.
struct MinedStrip {
    std::vector<Eigen::Vector2d> vertices;
    double                       amount{0.0};       ///< Largest possible subsidence [m].
    double                       radius{0.0};       ///< Of main influences, depth / tan beta [m].
    double                       time{0.0};         ///< [year]
};

/// @brief Deformation of the surface; the axes are those of the panels.
struct GroundState {
    double          subsidence{0.0};                                ///< Positive down [m].
    Eigen::Vector2d tilt{Eigen::Vector2d::Zero()};          ///< Gradient of the subsidence, down the slope.
    Eigen::Matrix2d curvature{Eigen::Matrix2d::Zero()};     ///< Positive = convex surface [1/m].
    Eigen::Vector2d movement{Eigen::Vector2d::Zero()};      ///< Horizontal [m].
    Eigen::Matrix2d strain{Eigen::Matrix2d::Zero()};        ///< Horizontal, positive = extension.

    /// @brief Adds a multiple of another state.
    void add(const GroundState& other, double factor);
};

/**
 * @brief Divides a panel into strips parallel to the face, not wider than a tenth of the radius.
 *
 * A panel mined at once stays whole.
 *
 * @throws DataException for a wrong depth, thickness, factor or time.
 */
[[nodiscard]] std::vector<MinedStrip> minedStrips(const MinedPanel& panel, const KnotheParameters& rock);

/**
 * @brief Final deformation of a point by one strip.
 *
 * Subsidence is the integral of amount / R^2 * exp(-pi r^2 / R^2) over the strip (Knothe 1957).
 * The horizontal movement is horizontalFactor * R times the tilt (Budryk), to the mined area.
 * Everything is computed from integrals along the sides, without a grid.
 */
[[nodiscard]] GroundState finalState(const MinedStrip& strip, const Eigen::Vector2d& point,
                                     const KnotheParameters& rock);

/// @brief Share of the final deformation at a time, 1 - exp(-c (t - t0)), 0 before mining.
[[nodiscard]] double timeShare(const MinedStrip& strip, double time, const KnotheParameters& rock);

} // namespace loki::geodesy
