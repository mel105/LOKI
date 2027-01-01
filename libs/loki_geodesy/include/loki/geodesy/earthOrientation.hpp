#pragma once

#include <loki/geodesy/orbitElements.hpp>
#include <loki/geodesy/skyTime.hpp>

#include <Eigen/Dense>

#include <vector>

namespace loki::geodesy {

/**
 * @brief Turning of the Earth and positions of the Sun and the Moon in an interval of time.
 *
 * The inertial system is GCRS, its axes are those of J2000 to 0.02 arcsec. The Earth turns by the
 * model IAU 2006/2000A, UT1 and the pole are those of SkyTime. The Sun is that of VSOP2000, the Moon that of Meeus (about 10 arcsec). The slow values
 * are computed every 3 hours and interpolated.
 */
class EarthOrientation {
public:

    /// @brief Prepares the values from first to last.
    /// @throws DataException if last is before first, or the interval is longer than 400 days.
    EarthOrientation(const SkyTime& first, const SkyTime& last);

    /// @brief Matrix that turns a vector from GCRS to the system fixed to the Earth.
    [[nodiscard]] Eigen::Matrix3d toEarth(const SkyTime& time) const;

    /// @brief Position and velocity fixed to the Earth.
    [[nodiscard]] OrbitState toEarth(const SkyTime& time, const OrbitState& inertial) const;

    /// @brief Position and velocity in GCRS.
    [[nodiscard]] OrbitState toInertial(const SkyTime& time, const OrbitState& fixed) const;

    /// @brief Vector from the centre of the Earth to the Sun, GCRS [m].
    [[nodiscard]] Eigen::Vector3d sun(const SkyTime& time) const;

    /// @brief Vector from the centre of the Earth to the Moon, GCRS [m].
    [[nodiscard]] Eigen::Vector3d moon(const SkyTime& time) const;

private:
    /// Celestial pole X, Y and s [rad]; UT1 - TAI [s]; Sun [m]; Moon [m]; pole on the Earth x, y [rad].
    using Node = Eigen::Matrix<double, 12, 1>;

    SkyTime           m_first;      ///< Of the first node.
    JulianDate        m_tai;        ///< The same time.
    std::vector<Node> m_nodes;

    [[nodiscard]] Node _at(const SkyTime& time) const;

    /// Vector of the rotation in the system fixed to the Earth [rad/s].
    [[nodiscard]] Eigen::Vector3d _rotation(const SkyTime& time) const;
};

/// @brief True if the centre of the Sun is not behind the Earth. Vectors from the centre of the Earth [m].
[[nodiscard]] bool isSunlit(const Eigen::Vector3d& satellite, const Eigen::Vector3d& sun);

/// @brief Part of the disc of the Sun that the Earth does not cover, 0 - 1.
[[nodiscard]] double sunlitFraction(const Eigen::Vector3d& satellite, const Eigen::Vector3d& sun);

} // namespace loki::geodesy
