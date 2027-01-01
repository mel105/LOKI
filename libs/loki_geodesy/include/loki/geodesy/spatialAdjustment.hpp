#pragma once

#include <loki/geodesy/networkEstimate.hpp>

#include <Eigen/Dense>

#include <cstddef>
#include <functional>
#include <optional>
#include <string>
#include <vector>

/**
 * @file spatialAdjustment.hpp
 * @brief Least-squares adjustment of a network in space.
 *
 * Coordinates are geocentric (ECEF, ellipsoid GRS80), so the curvature of the Earth is in the
 * geometry and nothing is reduced to a map. Every station has its own horizon and vertical.
 */
namespace loki::geodesy {

/// @brief Point of a network in space.
struct SpatialPoint {
    std::string                    id;
    NetworkPointRole               role{NetworkPointRole::NEW};
    std::optional<Eigen::Vector3d> position;                               ///< ECEF [m].
    Eigen::Matrix3d                covariance{Eigen::Matrix3d::Zero()};    ///< Of WEIGHTED: E, N, U [m^2].
    /// Deflection of the vertical to the north (xi) and to the east (eta) [rad].
    Eigen::Vector2d                deflection{Eigen::Vector2d::Zero()};
    /// Height of the geoid above the ellipsoid [m]; empty = SpatialSettings::geoidHeight.
    std::optional<double>          geoidHeight;
};

/// @brief Kind of a measurement.
enum class SpatialObservationType {
    DISTANCE,       ///< Slope distance between the instrument and the target [m].
    DIRECTION,      ///< Reading of the horizontal circle [rad].
    ANGLE,          ///< Horizontal, from `target` clockwise to `secondTarget` [rad].
    AZIMUTH,        ///< Horizontal, clockwise from the north of the station [rad].
    ZENITH,         ///< Zenith angle, bent by refraction [rad].
    HEIGHT,         ///< Levelled height of `target` minus that of `station` [m].
    VECTOR          ///< GNSS vector `target` - `station` in the system `axes` [m].
};

/// @brief One measurement; the values of all types but VECTOR have only the first component.
struct SpatialObservation {
    SpatialObservationType type;
    std::size_t            station;
    std::size_t            target;
    std::size_t            secondTarget{0};          ///< Only for ANGLE.
    std::size_t            set{0};                   ///< Only for DIRECTION: readings with one orientation.
    Eigen::Vector3d        value{Eigen::Vector3d::Zero()};
    Eigen::Matrix3d        covariance{Eigen::Matrix3d::Zero()};
    /// Only for VECTOR: rotation from ECEF to the axes of the value and its covariance.
    Eigen::Matrix3d        axes{Eigen::Matrix3d::Identity()};
    double                 instrumentHeight{0.0};    ///< Above the station [m], DISTANCE and ZENITH.
    double                 targetHeight{0.0};        ///< Above the target [m], DISTANCE and ZENITH.
};

/// @brief Settings of adjustSpatial().
struct SpatialSettings : NetworkSettings {
    /// Coefficient of refraction: radius of the Earth / radius of the line of sight.
    double refraction{0.13};
    bool   estimateRefraction{false};      ///< One common coefficient from the zenith angles.
    /// Height of the geoid [m] at a latitude and longitude [deg]; empty = zero.
    std::function<double(double, double)> geoidHeight;
};

/// @brief Test of a measurement in space.
using SpatialResidual = NetworkResidual<3>;

/// @brief Result of adjustSpatial(): ECEF coordinates of the points and their covariance.
struct SpatialEstimate : NetworkEstimate<3> {
    double refraction{0.0};
    double sigmaRefraction{0.0};           ///< 0 if the coefficient was given.
};

/**
 * @brief Approximate coordinates of all points computed from the measurements.
 *
 * The plan comes from approximatePositions() of the network in a plane, heights from zenith
 * angles, levelling and vectors.
 *
 * @throws DataException with the name of a point that cannot be computed.
 */
[[nodiscard]] std::vector<Eigen::Vector3d>
approximateSpatial(const std::vector<SpatialPoint>&       points,
                   const std::vector<SpatialObservation>& observations,
                   const SpatialSettings&                 settings);

/**
 * @brief Values that planned measurements should have, see expectedHorizontal().
 * @throws DataException if the input is wrong.
 */
[[nodiscard]] std::vector<SpatialObservation>
expectedSpatial(const std::vector<SpatialPoint>& points, std::vector<SpatialObservation> observations,
                const SpatialSettings& settings);

/**
 * @brief Adjusts the network by unknown coordinates (Gauss-Newton iterations).
 *
 * In a free network all points are unknown; from all solutions with the same shape the one
 * nearest to the approximate coordinates is taken. It needs a length (distances or vectors) and
 * the vertical (zenith angles, height differences or vectors).
 *
 * @throws DataException if the measurements do not determine the network or the input is wrong,
 *         ConvergenceException if the approximate coordinates are too far.
 */
[[nodiscard]] SpatialEstimate adjustSpatial(const std::vector<SpatialPoint>&       points,
                                            const std::vector<SpatialObservation>& observations,
                                            const SpatialSettings&                 settings);

} // namespace loki::geodesy
