#pragma once

#include <loki/geodesy/coordTransform.hpp>
#include <loki/gnss/gnssTypes.hpp>
#include <loki/gnss/gnssUtils.hpp>
#include <loki/gnss/keplerOrbit.hpp>
#include <loki/math/ellipsoid.hpp>

#include <Eigen/Dense>

#include <array>
#include <cmath>
#include <limits>
#include <map>
#include <numbers>
#include <utility>

/**
 * @file skyTable.hpp
 * @brief Directions to satellites from broadcast orbits (internal).
 */
namespace loki::gnss {

/// Constellation and number of a satellite.
using SatKey = std::pair<GnssSystem, int>;

inline constexpr double SKY_TO_RAD = std::numbers::pi / 180.0;
inline constexpr double SKY_STEP_S = 60.0;      ///< Positions between are interpolated, error 250 m.

/// Direction to a satellite.
struct Direction {
    double elevation{std::numeric_limits<double>::quiet_NaN()};     // [deg]
    double azimuth  {std::numeric_limits<double>::quiet_NaN()};     // [deg]
    bool   valid    {false};
};

/// Elevation and azimuth of satellites from broadcast orbits, tabulated by minutes.
class Sky {
public:
    Sky(const NavFile& nav, const std::array<double, 3>& station)
        : m_nav(nav), m_station(station[0], station[1], station[2])
    {
        const auto geod = geodesy::ecef2geod({station[0], station[1], station[2]},
                                             math::makeEllipsoid(math::EllipsoidModel::WGS84));
        m_rotation = geodesy::ecefEnuRotMat(geod.lat, geod.lon);
    }

    Direction look(const SatKey& sat, const GpsTime& t)
    {
        const double    node = t.totalSeconds() / SKY_STEP_S;
        const long long k    = static_cast<long long>(std::floor(node));
        const double    f    = node - static_cast<double>(k);
        const SatState  a    = _state(sat, k);
        if (!a.valid) return {};
        const SatState b = f > 0.0 ? _state(sat, k + 1) : a;
        if (!b.valid) return {};
        const Eigen::Vector3d p(a.x + f * (b.x - a.x), a.y + f * (b.y - a.y), a.z + f * (b.z - a.z));
        const Eigen::Vector3d enu = m_rotation * (p - m_station);
        Direction             d;
        d.elevation = std::atan2(enu.z(), std::hypot(enu.x(), enu.y())) / SKY_TO_RAD;
        d.azimuth   = std::atan2(enu.x(), enu.y()) / SKY_TO_RAD;
        if (d.azimuth < 0.0) d.azimuth += 360.0;
        d.valid = true;
        return d;
    }

private:
    SatState _state(const SatKey& sat, long long k)
    {
        auto& table = m_table[sat];
        const auto it = table.find(k);
        if (it != table.end()) return it->second;
        const GpsTime t = shiftTime(GpsTime{}, static_cast<double>(k) * SKY_STEP_S);
        return table[k] = KeplerOrbit::compute(m_nav, sat.first, sat.second, t);
    }

    const NavFile&                                m_nav;
    Eigen::Vector3d                               m_station;
    Eigen::Matrix3d                               m_rotation;
    std::map<SatKey, std::map<long long, SatState>> m_table;
};

} // namespace loki::gnss
