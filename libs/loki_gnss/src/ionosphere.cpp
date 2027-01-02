#include <loki/gnss/ionosphere.hpp>
#include <loki/gnss/ionexFile.hpp>
#include <loki/gnss/stationTec.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <utility>

namespace loki::gnss {

namespace {

constexpr double DEG       = std::numbers::pi / 180.0;
constexpr double TECU_TERM = 40.308e16;             // delay [m] = term * TEC [TECU] / f^2

} // namespace

KlobucharModel::KlobucharModel(const std::array<double, 4>& alpha,
                                const std::array<double, 4>& beta)
    : m_alpha(alpha)
    , m_beta(beta)
{}

// =============================================================================
//  delay  (IS-GPS-200 section 20.3.3.5.2.5)
//
//  Input angles are in radians. The algorithm uses semi-circles internally.
//  The formula gives the delay on L1, other frequencies are scaled by 1/f^2.
// =============================================================================

double KlobucharModel::delay(const CorrectionInput& in) const
{
    // Convert elevation to semi-circles for the IS-GPS-200 formula.
    const double elSC = in.elevation / std::numbers::pi;

    // Earth central angle between user and ionosphere pierce point [semi-circles].
    const double psi = 0.0137 / (elSC + 0.11) - 0.022;

    // Geodetic latitude of pierce point [semi-circles].
    double phi_i = in.lat / std::numbers::pi + psi * std::cos(in.azimuth);
    phi_i = std::clamp(phi_i, -0.416, 0.416);

    // Geodetic longitude of pierce point [semi-circles].
    const double lambda_i = in.lon / std::numbers::pi
        + psi * std::sin(in.azimuth) / std::cos(phi_i * std::numbers::pi);

    // Geomagnetic latitude of pierce point [semi-circles].
    const double phi_m = phi_i
        + 0.064 * std::cos((lambda_i - 1.617) * std::numbers::pi);

    // Local time at pierce point [s].
    double t = 4.32e4 * lambda_i + in.gpsSow;
    t = std::fmod(t, 86400.0);
    if (t < 0.0) t += 86400.0;

    // Amplitude of cosine term [s] -- must be >= 0.
    double Amp = m_alpha[0]
               + m_alpha[1] * phi_m
               + m_alpha[2] * phi_m * phi_m
               + m_alpha[3] * phi_m * phi_m * phi_m;
    Amp = std::max(Amp, 0.0);

    // Period of cosine term [s] -- must be >= 72000 s.
    double Per = m_beta[0]
               + m_beta[1] * phi_m
               + m_beta[2] * phi_m * phi_m
               + m_beta[3] * phi_m * phi_m * phi_m;
    Per = std::max(Per, 72000.0);

    // Phase argument [rad].
    const double x = 2.0 * std::numbers::pi * (t - 50400.0) / Per;

    // Obliquity factor (slant vs. zenith).
    const double F = 1.0 + 16.0 * std::pow(0.53 - elSC, 3.0);

    // Vertical delay [s], using cosine approximation when |x| < pi/2.
    const double T_iono = (std::fabs(x) < 1.57)
        ? (5.0e-9 + Amp * (1.0 - x*x / 2.0 + x*x*x*x / 24.0)) * F
        : 5.0e-9 * F;

    const double delayM = T_iono * SPEED_OF_LIGHT;

    // Sanity check: reject non-finite or physically implausible results.
    if (!std::isfinite(delayM) || delayM < 0.0 || delayM > 50.0)
        return 0.0;

    const double ratio = L1_FREQUENCY_HZ / in.frequencyHz;
    return delayM * ratio * ratio;
}

// =============================================================================
//  IonexModel
// =============================================================================

IonexModel::IonexModel(IonexFile maps, std::unique_ptr<CorrectionModel> fallback)
    : m_maps(std::move(maps))
    , m_fallback(std::move(fallback))
    , m_modified(m_maps.mappingFunction != "COSZ")
{}

double IonexModel::delay(const CorrectionInput& in) const
{
    // Maps have geocentric latitudes, elevations and azimuths stay geodetic as at CODE.
    const double lat       = std::atan2(in.staZ, std::hypot(in.staX, in.staY)) / DEG;
    const double elevation = in.elevation / DEG;
    const auto   pierce    = piercePoint(lat, in.lon / DEG, elevation, in.azimuth / DEG, m_maps.mapHeight);
    const double vtec      = ionexVtec(m_maps, GpsTime{in.gpsWeek, in.gpsSow}, pierce.latDeg, pierce.lonDeg);
    ++m_nAll;
    const double metresPerUnit = TECU_TERM / (in.frequencyHz * in.frequencyHz);
    if (std::isfinite(vtec)) {
        ++m_nFromMaps;
        return metresPerUnit * vtec * ionoMapping(elevation, m_maps.mapHeight, m_modified);
    }
    if (!m_fallback) return std::numeric_limits<double>::quiet_NaN();

    // Two different levels of TEC in one solution would spoil the height, so the
    // other model only gives the shape and the maps over the station its size.
    const double slant = m_fallback->delay(in);
    const double over  = ionexVtec(m_maps, GpsTime{in.gpsWeek, in.gpsSow}, lat, in.lon / DEG);
    CorrectionInput zenith = in;
    zenith.elevation       = std::numbers::pi / 2.0;
    const double vertical  = m_fallback->delay(zenith);
    return std::isfinite(over) && vertical > 0.0 ? slant * metresPerUnit * over / vertical : slant;
}

double IonexModel::mapPercent() const
{
    return m_nAll == 0 ? 0.0 : 100.0 * static_cast<double>(m_nFromMaps) / static_cast<double>(m_nAll);
}

} // namespace loki::gnss
