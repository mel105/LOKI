#pragma once

#include <loki/geodesy/satelliteOrbit.hpp>

#include <Eigen/Dense>

#include <cstddef>
#include <memory>
#include <vector>

namespace loki::geodesy {

/// @brief Measured position of a satellite.
struct ObservedPosition {
    SkyTime         time;
    Eigen::Vector3d position{Eigen::Vector3d::Zero()};          ///< GCRS [m].
    Eigen::Matrix3d covariance{Eigen::Matrix3d::Identity()};    ///< GCRS [m^2].
};

/// @brief Settings of the determination of an orbit.
struct OrbitFitOptions {
    OrbitForces forces{};                   ///< Of the model; the sunlight is the first value if it is estimated.
    bool        estimateSunlight{false};    ///< The pressure of the sunlight is the seventh unknown.
    bool        aPosteriori{true};          ///< Accuracy from the residuals, false = from the covariances only.
    bool        removeOutliers{false};      ///< Leaves the suspicious positions out, one after another.
    double      significance{0.001};        ///< Chance that good data have any suspicious position.
};

/// @brief Measured position compared with the determined orbit.
struct OrbitResidual {
    SkyTime         time;
    OrbitState      orbit;                                  ///< Determined, GCRS.
    /// Measured minus determined position: up, along the flight, across it [m].
    Eigen::Vector3d difference{Eigen::Vector3d::Zero()};
    double          sigma{0.0};                             ///< Of the determined position in space [m].
    bool            used{true};
    bool            suspicious{false};
    double          pValue{1.0};                            ///< NaN = cannot be tested.
};

/// @brief Orbit determined from positions.
struct OrbitFit {
    SkyTime                    epoch;           ///< Time of the first position.
    OrbitState                 state;           ///< At the epoch, GCRS.
    OrbitForces                forces;          ///< With the estimated sunlight.
    /// Of position [m], velocity [m/s], and of the sunlight [m^2/kg] if it is estimated.
    Eigen::MatrixXd            covariance;
    int                        dof{0};
    double                     sigma0{0.0};
    double                     globalPValue{1.0};   ///< Two-sided test of sigma0 = 1.
    double                     rms{0.0};            ///< Distance from the used positions [m].
    std::vector<OrbitResidual> residuals;           ///< In the order of the input.
};

/**
 * @brief Velocity at the first of two positions on an ellipse of Kepler (problem of Lambert).
 * @param seconds Time of the flight, shorter than one half of a revolution.
 * @throws AlgorithmException if no such ellipse exists.
 */
[[nodiscard]] Eigen::Vector3d velocityBetween(const Eigen::Vector3d& first, const Eigen::Vector3d& second,
                                              double seconds);

/**
 * @brief Determines the orbit from positions by least squares.
 *
 * The first approximation comes from pairs of near positions, then the orbit is fitted to a longer
 * and longer part of the data. The unknowns are position and velocity at the first time, and the
 * pressure of the sunlight if it is wanted.
 *
 * @param observed Positions in the order of time.
 * @param earth    Orientation for the whole interval.
 * @throws DataException for too few positions, or if all of them are farther apart than a third of
 *         a revolution; ConvergenceException if the orbit does not fit the data.
 */
[[nodiscard]] OrbitFit fitOrbit(const std::vector<ObservedPosition>& observed, const OrbitFitOptions& options,
                                const std::shared_ptr<const EarthOrientation>& earth);

/// @brief Standard deviations of the elements, in metres, radians and without a unit.
[[nodiscard]] OrbitElements elementsAccuracy(const OrbitState& state, const Eigen::MatrixXd& covariance);

/// @brief Difference in the directions up, along the flight and across it of the orbit [m].
[[nodiscard]] Eigen::Vector3d orbitDifference(const Eigen::Vector3d& position, const OrbitState& orbit);

} // namespace loki::geodesy
