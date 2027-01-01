#pragma once

#include <loki/geodesy/networkEstimate.hpp>

#include <Eigen/Dense>

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

/**
 * @file horizontalAdjustment.hpp
 * @brief Least-squares adjustment of a network in a plane.
 *
 * Coordinates are (E, N), or (Y, X) of S-JTSK. In both cases a bearing is measured clockwise
 * from the second axis: bearing = atan2(difference of the first, of the second coordinate).
 */
namespace loki::geodesy {

/// @brief How a point enters the adjustment.
using PlanPointRole = NetworkPointRole;

/// @brief Point of a horizontal network.
struct PlanPoint {
    std::string                    id;
    PlanPointRole                  role{PlanPointRole::NEW};
    std::optional<Eigen::Vector2d> position;                               ///< [m]
    Eigen::Matrix2d                covariance{Eigen::Matrix2d::Zero()};    ///< Of WEIGHTED [m^2].
};

/// @brief Kind of a measurement.
enum class PlanObservationType {
    DISTANCE,       ///< In the plane [m].
    DIRECTION,      ///< Reading of the horizontal circle [rad].
    ANGLE,          ///< From the direction to `target` clockwise to `secondTarget` [rad].
    BEARING,        ///< Clockwise from the second axis [rad].
    VECTOR          ///< Difference of the coordinates `target` - `station` [m].
};

/// @brief One measurement; the values of all types but VECTOR have only the first component.
struct PlanObservation {
    PlanObservationType type;
    std::size_t         station;
    std::size_t         target;
    std::size_t         secondTarget{0};     ///< Only for ANGLE.
    std::size_t         set{0};              ///< Only for DIRECTION: readings with one orientation.
    Eigen::Vector2d     value{Eigen::Vector2d::Zero()};
    Eigen::Matrix2d     covariance{Eigen::Matrix2d::Zero()};
};

/// @brief Settings of adjustHorizontal().
using HorizontalSettings = NetworkSettings;
/// @brief Test of a measurement in a plane.
using PlanResidual = NetworkResidual<2>;
/// @brief Result of adjustHorizontal(): coordinates E, N of the points.
using HorizontalEstimate = NetworkEstimate<2>;

/**
 * @brief Approximate coordinates of all points computed from the measurements.
 *
 * Uses vectors, bearings with distances, intersections of two bearings and free stations with
 * directions and distances to two known points.
 *
 * @throws DataException with the name of a point that cannot be computed.
 */
[[nodiscard]] std::vector<Eigen::Vector2d>
approximatePositions(const std::vector<PlanPoint>&       points,
                     const std::vector<PlanObservation>& observations);

/**
 * @brief Values that planned measurements should have at the approximate coordinates.
 *
 * Adjusted with a priori accuracy they give the accuracy and reliability expected from the
 * network: these depend on the geometry and the accuracy of the instruments only.
 *
 * @param points       All of them need coordinates.
 * @param observations Their values are replaced: any valid value will do. The first reading of
 *                     every set of directions is zero.
 * @param settings     Of the adjustment that will follow.
 * @throws DataException if the input is wrong.
 */
[[nodiscard]] std::vector<PlanObservation>
expectedHorizontal(const std::vector<PlanPoint>& points, std::vector<PlanObservation> observations,
                   const HorizontalSettings& settings);

/**
 * @brief Adjusts the network by unknown coordinates (Gauss-Newton iterations).
 *
 * In a free network all points are unknown; from all solutions with the same shape the one
 * nearest to the approximate coordinates is taken (sum of squared shifts of all points).
 * Suspicious values that cannot be told apart are never left out.
 *
 * @throws DataException if the measurements do not determine the network or the input is wrong,
 *         ConvergenceException if the approximate coordinates are too far.
 */
[[nodiscard]] HorizontalEstimate
adjustHorizontal(const std::vector<PlanPoint>&       points,
                 const std::vector<PlanObservation>& observations,
                 const HorizontalSettings&           settings);

} // namespace loki::geodesy
