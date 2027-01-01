#pragma once

#include <Eigen/Dense>

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

namespace loki::geodesy {

/// @brief One station with its horizontal velocity; the plate moves it along the ellipsoid.
struct PlateStation {
    std::string name;
    double      latDeg{0.0};                    ///< Geodetic latitude.
    double      lonDeg{0.0};
    std::size_t plate{0};                       ///< Index of the plate.
    /// East, north [mm/yr]; nothing = the velocity is only computed from the model.
    std::optional<Eigen::Vector2d> velocity;
    Eigen::Matrix2d covariance{Eigen::Matrix2d::Zero()};    ///< [mm^2/yr^2]
    bool        excluded{false};                ///< Left out by the user, but compared with the model.
};

/// @brief What estimatePlateMotion() does.
struct PlateSettings {
    bool   originRate{false};       ///< Estimate a common velocity of the origin of the frame.
    bool   scaleBySigma0{true};     ///< Accuracy from the fit (F tests), false = from the velocities.
    bool   removeOutliers{false};   ///< Leave out stations that move differently, the worst one first.
    double significance{0.01};      ///< Of the tests, in (0, 1).
};

/// @brief How a station agrees with its plate.
enum class PlateFit {
    GOOD,           ///< Moves like the plate.
    DIFFERENT,      ///< Moves differently, but it was used.
    REMOVED,        ///< Moves differently and was left out.
    EXCLUDED,       ///< Left out by the user.
    UNCHECKED,      ///< Nothing checks it, the plate has too few stations.
    MODEL_ONLY      ///< Without a velocity.
};

/// @brief Velocity of a station by the model and the difference from the given one.
struct PlateVelocity {
    Eigen::Vector2d model{Eigen::Vector2d::Zero()};             ///< East, north [mm/yr].
    Eigen::Matrix2d modelCovariance{Eigen::Matrix2d::Zero()};
    Eigen::Vector2d residual{Eigen::Vector2d::Zero()};          ///< Given minus model, NaN without it.
    Eigen::Matrix2d residualCovariance{Eigen::Matrix2d::Zero()};
    double          pValue{0.0};    ///< Chance of such a difference for a station of the plate, or NaN.
    PlateFit        fit{PlateFit::MODEL_ONLY};
};

/// @brief Euler pole: the axis of the rotation where it leaves the Earth and its rate.
struct EulerPole {
    double          latDeg{0.0};        ///< Geocentric latitude.
    double          lonDeg{0.0};
    double          rate{0.0};          ///< [deg/Myr], counterclockwise seen from above.
    double          sigmaRate{0.0};
    /// Of the place of the pole on the sphere, east and north [deg^2].
    Eigen::Matrix2d covariance{Eigen::Matrix2d::Zero()};
};

/// @brief Rotation of a plate, or of one plate relative to another one.
struct PlateRotation {
    Eigen::Vector3d omega{Eigen::Vector3d::Zero()};         ///< About the axes X, Y, Z [mas/yr].
    Eigen::Matrix3d covariance{Eigen::Matrix3d::Zero()};    ///< [mas^2/yr^2]
    double          pValue{0.0};    ///< Chance of such a rotation if there is none.
    EulerPole       pole;
};

/// @brief Result of estimatePlateMotion().
struct PlateMotion {
    std::vector<PlateRotation> plates;
    std::vector<std::size_t>   used;            ///< Count of the stations used for every plate.
    Eigen::Vector3d            originRate{Eigen::Vector3d::Zero()};     ///< [mm/yr]
    Eigen::Matrix3d            originCovariance{Eigen::Matrix3d::Zero()};
    /// Of all unknowns: three rotations [mas/yr] of every plate, then the origin [mm/yr] if estimated.
    Eigen::MatrixXd            covariance;
    std::vector<PlateVelocity> stations;
    std::vector<std::size_t>   removed;         ///< Stations in the order they were left out.
    double                     vTPv{0.0};
    int                        dof{0};
    double                     sigma0{0.0};     ///< NaN without redundancy.
    double                     pValue{0.0};     ///< Of sigma0 = 1 (two sides), NaN without redundancy.
    double                     varianceFactor{1.0};     ///< Already contained in all covariances.
    bool                       scaled{false};   ///< The variance factor was estimated from the fit.
};

/// @brief Pole of a rotation [mas/yr] with its accuracy; NaN for no rotation.
[[nodiscard]] EulerPole eulerPole(const Eigen::Vector3d& omega, const Eigen::Matrix3d& covariance);

/**
 * @brief Rotations of rigid plates from horizontal velocities of stations by least squares.
 *
 * The model is v = T + omega x X on the GRS80 ellipsoid, projected to east and north;
 * T is common to all plates and zero unless it is estimated.
 *
 * @param stations Stations of all plates; each velocity needs a positive definite covariance.
 * @param plates   Names of the plates, for the messages.
 * @throws DataException when a plate has fewer than two different stations with a velocity, or
 *         the stations do not separate the velocity of the origin from the rotations.
 */
[[nodiscard]] PlateMotion estimatePlateMotion(const std::vector<PlateStation>& stations,
                                              const std::vector<std::string>&  plates,
                                              const PlateSettings&             settings);

/// @brief Rotation of the plate `moving` seen from the plate `fixed`.
[[nodiscard]] PlateRotation relativeRotation(const PlateMotion& motion, std::size_t moving,
                                             std::size_t fixed);

} // namespace loki::geodesy
