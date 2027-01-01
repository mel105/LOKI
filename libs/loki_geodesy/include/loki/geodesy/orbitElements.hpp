#pragma once

#include <Eigen/Dense>

#include <string>

namespace loki::geodesy {

/// @brief Gravity constant of the Earth with the atmosphere, EGM2008 [m^3/s^2].
inline constexpr double EARTH_GM = 3.986004415e14;

/// @brief Position and velocity from the centre of the Earth.
struct OrbitState {
    Eigen::Vector3d position{Eigen::Vector3d::Zero()};      ///< [m]
    Eigen::Vector3d velocity{Eigen::Vector3d::Zero()};      ///< [m/s]
};

/**
 * @brief Keplerian elements of an elliptic orbit.
 *
 * An orbit in the plane of the equator has no node: the node is then 0. A circular orbit has no
 * perigee: the argument of perigee is then 0 and the anomaly is counted from the node.
 */
struct OrbitElements {
    double semiMajorAxis{0.0};          ///< [m]
    double eccentricity{0.0};           ///< In [0, 1).
    double inclination{0.0};            ///< In [0, pi] [rad].
    double node{0.0};                   ///< Right ascension of the ascending node [rad].
    double perigee{0.0};                ///< Argument of perigee [rad].
    double meanAnomaly{0.0};            ///< [rad]
};

/// @brief Kinds of the angle along the orbit.
enum class AnomalyKind {
    MEAN,           ///< Grows evenly with time.
    TRUE,           ///< Seen from the centre of the Earth.
    ECCENTRIC       ///< Seen from the centre of the ellipse, on the circle around it.
};

/// @brief Parses "mean", "true", "eccentric".
/// @throws ConfigException for another text.
[[nodiscard]] AnomalyKind anomalyFromString(const std::string& text);

/// @brief Solves the equation of Kepler M = E - e sin E.
/// @throws DataException for an eccentricity outside [0, 1).
[[nodiscard]] double eccentricAnomaly(double meanAnomaly, double eccentricity);

/// @brief Converts an anomaly to another kind, the result is in [0, 2 pi).
[[nodiscard]] double convertAnomaly(double anomaly, double eccentricity, AnomalyKind from, AnomalyKind to);

/**
 * @brief Position and velocity from the elements.
 * @throws DataException for an orbit that is not an ellipse.
 */
[[nodiscard]] OrbitState stateFromElements(const OrbitElements& elements, double gm = EARTH_GM);

/**
 * @brief Elements from the position and velocity.
 * @throws DataException for a parabola, a hyperbola or a fall along a line.
 */
[[nodiscard]] OrbitElements elementsFromState(const OrbitState& state, double gm = EARTH_GM);

/// @brief Change of the mean angular position in time, sqrt(gm / a^3) [rad/s].
[[nodiscard]] double meanMotion(const OrbitElements& elements, double gm = EARTH_GM);

/// @brief Period of one revolution [s].
[[nodiscard]] double orbitPeriod(const OrbitElements& elements, double gm = EARTH_GM);

/// @brief The elements after some time on the unperturbed ellipse.
[[nodiscard]] OrbitElements movedAlong(const OrbitElements& elements, double seconds, double gm = EARTH_GM);

/// @brief Mean turning of the orbit by the flattening of the Earth.
struct OrbitPrecession {
    double nodeRate{0.0};       ///< [rad/s], negative = to the west.
    double perigeeRate{0.0};    ///< [rad/s]
};

/// @brief Turning of the node and of the perigee from the term J2 of the gravity field.
[[nodiscard]] OrbitPrecession flatteningPrecession(const OrbitElements& elements);

} // namespace loki::geodesy
