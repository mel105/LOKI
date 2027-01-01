#pragma once

#include <loki/geodesy/loadLove.hpp>
#include <loki/math/spline.hpp>

#include <optional>

namespace loki::geodesy {

/// @brief Movement of the surface: up, and along the surface away from the load.
struct LoadResponse {
    double vertical{0.0};
    double horizontal{0.0};
};

/**
 * @brief Movement of the Earth surface around a load, from the load Love numbers.
 *
 * Sums of Legendre series, where the limit of the Love numbers is summed exactly and
 * only the rest numerically (Farrell 1972, Kummer transformation). The values are
 * tabulated once and then interpolated.
 */
class LoadGreen {
public:

    /// @brief Tabulates the functions; takes a fraction of a second.
    explicit LoadGreen(const LoveTable& love);

    /**
     * @brief Movement by a load of 1 kg at one point.
     * @param angle Distance from the load as an angle from the centre of the Earth, (0, pi] [rad].
     * @return [m]
     */
    [[nodiscard]] LoadResponse point(double angle) const;

    /**
     * @brief Integral of point() over the distance, r dr up to the given distance.
     *
     * Movement in the tip of a narrow sector with the load of 1 kg/m^2, for a sector of
     * 1 rad. A full circle around the point gives 2 pi times the vertical value.
     *
     * @param angle Radius of the sector as an angle, [0, pi] [rad].
     * @return [m]
     */
    [[nodiscard]] LoadResponse sector(double angle) const;

    /// @brief Radius of the Earth [m].
    [[nodiscard]] double radius() const { return m_radius; }

private:
    double m_radius;
    double m_scale;         ///< Radius / mass of the Earth [m/kg].
    // Values times 2 sin(angle / 2), and integrals divided by it, by the logarithm of the angle.
    std::optional<math::CubicSpline> m_vertical, m_horizontal, m_sectorVertical, m_sectorHorizontal;
};

} // namespace loki::geodesy
