#include <loki/geodesy/refraction.hpp>

#include <loki/core/exceptions.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>

using namespace loki;

namespace loki::geodesy {

namespace {

constexpr double TO_RAD        = std::numbers::pi / 180.0;
constexpr double KELVIN        = 273.15;
constexpr double GAS           = 8314.32;       // J / (kmol K)
constexpr double DRY_AIR       = 28.9644;       // kg / kmol
constexpr double WATER         = 18.0152;
constexpr double EARTH         = 6378120.0;     // m
constexpr double VAPOUR_POWER  = 18.36;         // of the temperature ratio
constexpr double TROPOPAUSE    = 11000.0;       // m
constexpr double TOP           = 80000.0;       // m
constexpr double LAPSE         = 0.0065;        // K/m
constexpr double WAVELENGTH    = 0.574;         // micrometres
constexpr double LOWEST        = -3.0 * TO_RAD;
constexpr double SEEN          = -1.0 * TO_RAD; // true elevation of a body still near the horizon
constexpr double DIP           = 20000.0;       // m, a ray that starts below the horizon falls first
constexpr int    STEPS         = 64;            // of each of the two layers

/// Index of refraction and r dn/dr.
struct Index {
    double n{1.0};
    double slope{0.0};
};

/// Layered atmosphere over the observer.
class Layers {
public:
    Layers(const Atmosphere& air, double pressure, double latitude, double height)
        : m_r0(EARTH + height), m_t0(air.temperatureC + KELVIN)
    {
        const double tc   = air.temperatureC;
        const double sat  = std::pow(10.0, (0.7859 + 0.03477 * tc) / (1.0 + 0.00412 * tc))
                           * (1.0 + pressure * (4.5e-6 + 6.0e-10 * tc * tc));
        const double pw   = pressure > 0.0
                              ? air.humidity * sat / (1.0 - (1.0 - air.humidity) * sat / pressure) : 0.0;
        const double wave = WAVELENGTH * WAVELENGTH;
        const double a    = (287.6155 + (1.62887 + 0.01360 / wave) / wave) * KELVIN / 1013.25 * 1.0e-6;
        const double g    = 9.784 * (1.0 - 0.0026 * std::cos(2.0 * latitude) - 2.8e-7 * height);
        m_hydrostatic     = g * DRY_AIR / GAS;
        m_gamma           = m_hydrostatic / LAPSE;
        const double w    = pw * (1.0 - WATER / DRY_AIR) * m_gamma / (VAPOUR_POWER - m_gamma);
        m_dry             = a * (pressure + w) / m_t0;
        m_wet             = (a * w + 11.2684e-6 * pw) / m_t0;
        const double top  = std::max(height, TROPOPAUSE);
        m_rt              = EARTH + top;
        m_tt              = m_t0 - LAPSE * (top - height);
        m_atTropopause    = troposphere(m_rt).n;
    }

    [[nodiscard]] Index troposphere(double r) const
    {
        const double x   = (m_t0 - LAPSE * (r - m_r0)) / m_t0;
        const double dry = m_dry * std::pow(x, m_gamma - 2.0), wet = m_wet * std::pow(x, VAPOUR_POWER - 2.0);
        return {1.0 + (dry - wet) * x,
                -r * LAPSE / m_t0 * ((m_gamma - 1.0) * dry - (VAPOUR_POWER - 1.0) * wet)};
    }

    [[nodiscard]] Index stratosphere(double r) const
    {
        const double b = m_hydrostatic / m_tt;
        const double w = (m_atTropopause - 1.0) * std::exp(-b * (r - m_rt));
        return {1.0 + w, -r * b * w};
    }

    [[nodiscard]] double r0() const { return m_r0; }
    [[nodiscard]] double tropopause() const { return m_rt; }

private:
    double m_r0, m_t0;
    double m_hydrostatic{0.0}, m_gamma{0.0}, m_dry{0.0}, m_wet{0.0};
    double m_rt{0.0}, m_tt{0.0}, m_atTropopause{1.0};
};

/**
 * Refraction in one layer: integral of r n' / (n + r n') over the zenith angle z. The radius for
 * a given z comes from n r sin(z) = constant (Snell's law in a sphere).
 */
template <typename Law>
double layer(const Law& law, double invariant, double zLow, double zHigh, double rLow, double rHigh)
{
    const double step = (zHigh - zLow) / STEPS;
    double       r = rLow, sum = 0.0;
    for (int i = 0; i <= STEPS; ++i) {
        const double s = std::sin(zLow + i * step);
        if (s > 1.0e-10) {
            for (int k = 0; k < 20; ++k) {
                const Index  x    = law(r);
                const double move = (x.n * r - invariant / s) / (x.n + x.slope);
                r                 = std::clamp(r - move, rLow - DIP, rHigh);
                if (std::abs(move) < 1.0e-4) break;
            }
        }
        const Index  x     = law(r);
        const double value = x.slope / (x.n + x.slope);
        sum += value * (i == 0 || i == STEPS ? 1.0 : i % 2 == 1 ? 4.0 : 2.0);
    }
    return sum * step / 3.0;        // Simpson
}

} // namespace

double standardPressure(double heightM)
{
    constexpr double SEA = 1013.25, TEMPERATURE = 288.15, POWER = 5.25588;
    return SEA * std::pow(std::max(0.0, 1.0 - LAPSE * heightM / TEMPERATURE), POWER);
}

double refraction(double elevation, const Atmosphere& air, double latitude, double heightM)
{
    if (!(elevation >= LOWEST)) throw DataException("The refraction is not known below -3 degrees.");
    const double z0 = std::numbers::pi / 2.0 - elevation;
    if (z0 <= 0.0) return 0.0;
    const double pressure = air.pressureHpa > 0.0 ? air.pressureHpa : standardPressure(heightM);
    const Layers air0(air, pressure, latitude, heightM);
    const auto   lower = [&](double r) { return air0.troposphere(r); };
    const auto   upper = [&](double r) { return air0.stratosphere(r); };

    const double invariant = lower(air0.r0()).n * air0.r0() * std::sin(z0);
    const double rt = air0.tropopause(), rs = EARTH + TOP;
    const double zt  = std::asin(invariant / (rt * lower(rt).n));
    const double zs  = std::asin(invariant / (rs * upper(rs).n));
    // z falls upwards, the slope is negative.
    return layer(lower, invariant, z0, zt, air0.r0(), rt) + layer(upper, invariant, zt, zs, rt, rs);
}

double apparentElevation(double trueElevation, const Atmosphere& air, double latitude, double heightM)
{
    if (!(trueElevation >= SEEN)) return std::numeric_limits<double>::quiet_NaN();
    constexpr double STEP = 1.0e-4;
    double           seen = trueElevation;
    for (int i = 0; i < 8; ++i) {       // Newton, near the horizon the refraction changes fast
        const double f     = seen - refraction(seen, air, latitude, heightM) - trueElevation;
        const double slope = 1.0 - (refraction(seen + STEP, air, latitude, heightM)
                                    - refraction(seen, air, latitude, heightM)) / STEP;
        seen -= f / slope;
        if (std::abs(f) < 1.0e-9) break;
    }
    return seen;
}

} // namespace loki::geodesy
