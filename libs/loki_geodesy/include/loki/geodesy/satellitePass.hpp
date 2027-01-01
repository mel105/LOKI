#pragma once

#include <loki/geodesy/satelliteOrbit.hpp>
#include <loki/geodesy/sunPosition.hpp>

#include <optional>
#include <vector>

namespace loki::geodesy {

/// @brief Satellite in the sky of an observer. Directions are geometric, without refraction.
struct SatelliteInSky {
    SkyTime time;
    double  azimuth{0.0};           ///< From the north clockwise, in [0, 2 pi) [rad].
    double  elevation{0.0};         ///< [rad]
    double  distance{0.0};          ///< [m]
    bool    sunlit{false};          ///< The satellite is not in the shadow of the Earth.
    double  sunElevation{0.0};      ///< Of the observer [rad].

    /// @brief True when the satellite shines on a dark sky: sunlit, the Sun 6 degrees under the horizon.
    [[nodiscard]] bool visible() const;
};

/// @brief One pass of a satellite over the lowest elevation.
struct SatellitePass {
    SatelliteInSky              rise, top, set;
    bool                        risesInside{true};      ///< False if the pass began before the interval.
    bool                        setsInside{true};       ///< False if it ends after the interval.
    std::optional<SkyTime>      visibleFrom;            ///< Longest part that can be seen by eye.
    std::optional<SkyTime>      visibleTo;
    std::vector<SatelliteInSky> track;
};

/// @brief Where a satellite is seen from a place.
class SatelliteView {
public:
    /// @brief Keeps references, the orbit and the orientation must live longer.
    SatelliteView(const SatelliteOrbit& orbit, const EarthOrientation& earth, const SkySite& site);

    /// @brief Direction, distance and light at one time.
    [[nodiscard]] SatelliteInSky at(const SkyTime& time) const;

    /**
     * @brief Passes between two times, the limits are found to 0.01 s.
     * @param lowest Elevation where a pass begins and ends [rad].
     */
    [[nodiscard]] std::vector<SatellitePass> passes(const SkyTime& first, const SkyTime& last, double lowest) const;

private:
    const SatelliteOrbit&   m_orbit;
    const EarthOrientation& m_earth;
    Eigen::Vector3d         m_place;        ///< Fixed to the Earth [m].
    Eigen::Matrix3d         m_toEnu;
};

} // namespace loki::geodesy
