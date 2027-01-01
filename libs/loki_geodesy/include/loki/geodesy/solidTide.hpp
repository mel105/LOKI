#pragma once

#include <loki/geodesy/coordTransform.hpp>
#include <loki/geodesy/earthOrientation.hpp>
#include <loki/geodesy/skyTime.hpp>

#include <Eigen/Dense>

#include <array>

namespace loki::geodesy {

/**
 * @brief Doodson's arguments of the tides [rad]: tau, s, h, p, N', p_s.
 *
 * tau is the mean lunar time of Greenwich, s, h, p the mean longitudes of the Moon, of the Sun and
 * of the perigee of the Moon, N' the negative longitude of the node, p_s the perigee of the Sun.
 */
[[nodiscard]] std::array<double, 6> doodsonArguments(const SkyTime& time);

/// @brief What raises the tide at one instant, common to all places.
struct TideRaisers {
    Eigen::Vector3d       moon;         ///< From the centre of the Earth, system of the Earth [m].
    Eigen::Vector3d       sun;
    std::array<double, 6> arguments;    ///< doodsonArguments().
};

/// @brief Positions of the Moon and the Sun in the system of the Earth.
[[nodiscard]] TideRaisers tideRaisers(const SkyTime& time, const EarthOrientation& earth);

/// @brief Movement of a place by the solid Earth tide, east, north, up [m].
struct SolidTideParts {
    Eigen::Vector3d moon{Eigen::Vector3d::Zero()};
    Eigen::Vector3d sun{Eigen::Vector3d::Zero()};
    /// Correction by frequency, mainly the resonance of the liquid core near one sidereal day.
    Eigen::Vector3d frequency{Eigen::Vector3d::Zero()};

    [[nodiscard]] Eigen::Vector3d total() const { return moon + sun + frequency; }
};

/**
 * @brief Solid Earth tide at one place by the IERS Conventions (2010), chapter 7.1.1.
 *
 * Step 1: tides of the second and third degree with Love numbers that depend on the latitude, and
 * the delay by the inner friction of the Earth. Step 2: corrections of 29 diurnal and 5 long-period
 * terms. The result contains also the part that never changes, see permanent(); coordinates in
 * ITRF are without all of it ("conventional tide free").
 */
class SolidTide {
public:

    /// @brief Place on the ellipsoid WGS84.
    explicit SolidTide(const GeodPoint& place);

    /// @brief Movement at an instant.
    [[nodiscard]] SolidTideParts movement(const TideRaisers& raisers) const;

    /// @brief Part of the movement that never changes: the mean tide, east, north, up [m].
    [[nodiscard]] Eigen::Vector3d permanent() const;

private:
    double          m_sinLat, m_cosLat;     ///< Geocentric latitude.
    double          m_lon;
    Eigen::Vector3d m_direction;            ///< From the centre of the Earth.
    Eigen::Matrix3d m_toEnu;                ///< From geocentric east, north, up to those of the ellipsoid.

    /// Steps of one body: mass relative to the Earth, geocentric east, north, up.
    [[nodiscard]] Eigen::Vector3d _body(const Eigen::Vector3d& position, double mass) const;
    [[nodiscard]] Eigen::Vector3d _frequency(const std::array<double, 6>& arguments) const;
};

} // namespace loki::geodesy
