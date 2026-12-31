#pragma once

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
enum class PlanPointRole {
    FIXED,          ///< Known coordinates that do not change.
    WEIGHTED,       ///< Known coordinates with an accuracy.
    NEW             ///< Unknown; the coordinates are approximate and may be missing.
};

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
struct HorizontalSettings {
    bool   free{false};            ///< Free network: the shape comes only from the measurements.
    bool   estimateScale{false};   ///< Common scale of the distances.
    bool   scaleBySigma0{true};    ///< Accuracy multiplied by sigma0 (a posteriori).
    bool   removeOutliers{false};  ///< Leave out the worst measurement and repeat.
    double significance{0.001};    ///< Of the test of one measurement.
    double power{0.8};             ///< Probability of finding the smallest detectable error.
};

/// @brief Adjusted value, test and reliability of a measurement; units as in PlanObservation.
struct PlanResidual {
    bool            used{true};
    int             dimension{1};
    Eigen::Vector2d correction{Eigen::Vector2d::Zero()};        ///< Adjusted minus measured value.
    Eigen::Vector2d sigmaCorrection{Eigen::Vector2d::Zero()};
    Eigen::Vector2d sigmaAdjusted{Eigen::Vector2d::Zero()};
    double          redundancy{0.0};          ///< Share of an error that the correction shows.
    double          statistic{0.0};           ///< v' * Qv^-1 * v with the given accuracy.
    double          pValue{0.0};              ///< NaN = cannot be tested.
    Eigen::Vector2d grossError{Eigen::Vector2d::Zero()};   ///< If only this value is wrong.
    double          detectable{0.0};          ///< Smallest error that the test finds, NaN = none.
    double          influence{0.0};           ///< Largest shift of a point by such an error [m].
    std::size_t     influencePoint{0};        ///< The point that it moves most.
    bool            suspicious{false};
    /// Group (from 1) of suspicious values whose errors cannot be told apart, 0 = none.
    std::size_t     group{0};
};

/// @brief Result of adjustHorizontal().
struct HorizontalEstimate {
    std::vector<Eigen::Vector2d> positions;       ///< Of all points [m].
    std::vector<Eigen::Vector2d> approximate;     ///< Before the adjustment [m].
    Eigen::MatrixXd              covariance;      ///< Of E, N of all points [m^2], 2n x 2n.
    std::vector<PlanResidual>    observations;
    /// Of the known points with an accuracy; indexed as the points, empty for the others.
    std::vector<std::optional<PlanResidual>> known;
    std::vector<double>          orientations;    ///< Bearing of the zero of every set [rad].
    std::vector<double>          sigmaOrientations;
    double                       scale{0.0};      ///< Measured distance = (1 + scale) * distance.
    double                       sigmaScale{0.0};
    std::size_t                  unknowns{0};
    int                          defect{0};       ///< Of a free network: missing shifts, rotation, scale.
    int                          dof{0};
    double                       sigma0{0.0};           ///< NaN without redundancy.
    double                       globalPValue{0.0};     ///< Two-sided chi-square test of sigma0.
    double                       varianceFactor{1.0};   ///< The covariance was multiplied by it.
    int                          iterations{0};
};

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
