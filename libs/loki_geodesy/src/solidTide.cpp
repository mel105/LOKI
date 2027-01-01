#include <loki/geodesy/solidTide.hpp>

#include <loki/math/ellipsoid.hpp>

#include <erfa.h>

#include <cmath>
#include <numbers>
#include <numeric>

using namespace loki;

namespace loki::geodesy {

namespace {

constexpr double PI         = std::numbers::pi;
constexpr double SUN_MASS   = 332946.0482;      // relative to the Earth
constexpr double MOON_MASS  = 0.0123000371;
constexpr double RADIUS     = 6378136.6;        // m
constexpr double MM         = 1.0e-3;
constexpr double H2 = 0.6078, H2_LATITUDE = -0.0006;
constexpr double L2 = 0.0847, L2_LATITUDE = 0.0002;
constexpr double H3 = 0.292, L3 = 0.015;
constexpr double L1_DIURNAL = 0.0012, L1_SEMIDIURNAL = 0.0024;
constexpr double DH_DIURNAL = -0.0025, DL_DIURNAL = -0.0007;            // imaginary parts
constexpr double DH_SEMIDIURNAL = -0.0022, DL_SEMIDIURNAL = -0.0007;
constexpr double MEAN_POTENTIAL = -0.31460;     // m, amplitude of the constant term

/// Correction of one term: in phase and out of phase, up and horizontal [mm].
struct Correction {
    std::array<int, 6> doodson;
    double             upIn, upOut, sideIn, sideOut;
};

/// IERS Conventions (2010), table 7.3a.
constexpr std::array<Correction, 29> DIURNAL{{
    {{1, -3, 0, 2, 0, 0}, -0.01, 0.0, 0.0, 0.0},    {{1, -3, 2, 0, 0, 0}, -0.01, 0.0, 0.0, 0.0},
    {{1, -2, 0, 1, -1, 0}, -0.02, 0.0, 0.0, 0.0},   {{1, -2, 0, 1, 0, 0}, -0.08, 0.0, -0.01, 0.01},
    {{1, -2, 2, -1, 0, 0}, -0.02, 0.0, 0.0, 0.0},   {{1, -1, 0, 0, -1, 0}, -0.10, 0.0, 0.0, 0.0},
    {{1, -1, 0, 0, 0, 0}, -0.51, 0.0, -0.02, 0.03}, {{1, -1, 2, 0, 0, 0}, 0.01, 0.0, 0.0, 0.0},
    {{1, 0, -2, 1, 0, 0}, 0.01, 0.0, 0.0, 0.0},     {{1, 0, 0, -1, 0, 0}, 0.02, 0.0, 0.0, 0.0},
    {{1, 0, 0, 1, 0, 0}, 0.06, 0.0, 0.0, 0.0},      {{1, 0, 0, 1, 1, 0}, 0.01, 0.0, 0.0, 0.0},
    {{1, 0, 2, -1, 0, 0}, 0.01, 0.0, 0.0, 0.0},     {{1, 1, -3, 0, 0, 1}, -0.06, 0.0, 0.0, 0.0},
    {{1, 1, -2, 0, -1, 0}, 0.01, 0.0, 0.0, 0.0},    {{1, 1, -2, 0, 0, 0}, -1.23, -0.07, 0.06, 0.01},
    {{1, 1, -1, 0, 0, -1}, 0.02, 0.0, 0.0, 0.0},    {{1, 1, -1, 0, 0, 1}, 0.04, 0.0, 0.0, 0.0},
    {{1, 1, 0, 0, -1, 0}, -0.22, 0.01, 0.01, 0.0},  {{1, 1, 0, 0, 0, 0}, 12.00, -0.80, -0.67, -0.03},
    {{1, 1, 0, 0, 1, 0}, 1.73, -0.12, -0.10, 0.0},  {{1, 1, 0, 0, 2, 0}, -0.04, 0.0, 0.0, 0.0},
    {{1, 1, 1, 0, 0, -1}, -0.50, -0.01, 0.03, 0.0}, {{1, 1, 1, 0, 0, 1}, 0.01, 0.0, 0.0, 0.0},
    {{1, 1, 1, 0, 1, -1}, -0.01, 0.0, 0.0, 0.0},    {{1, 1, 2, -2, 0, 0}, -0.01, 0.0, 0.0, 0.0},
    {{1, 1, 2, 0, 0, 0}, -0.11, 0.01, 0.01, 0.0},   {{1, 2, -2, 1, 0, 0}, -0.01, 0.0, 0.0, 0.0},
    {{1, 2, 0, -1, 0, 0}, -0.02, 0.0, 0.0, 0.0},
}};

/// IERS Conventions (2010), table 7.3b.
constexpr std::array<Correction, 5> LONG_PERIOD{{
    {{0, 0, 0, 0, 1, 0}, 0.47, 0.16, 0.23, 0.07},
    {{0, 0, 2, 0, 0, 0}, -0.20, -0.11, -0.12, -0.05},
    {{0, 1, 0, -1, 0, 0}, -0.11, -0.09, -0.08, -0.04},
    {{0, 2, 0, 0, 0, 0}, -0.13, -0.15, -0.11, -0.07},
    {{0, 2, 0, 0, 1, 0}, -0.05, -0.06, -0.05, -0.03},
}};

double angleOf(const std::array<int, 6>& doodson, const std::array<double, 6>& arguments)
{
    return std::inner_product(doodson.begin(), doodson.end(), arguments.begin(), 0.0);
}

} // namespace

std::array<double, 6> doodsonArguments(const SkyTime& time)
{
    constexpr double J2000 = 2451545.0, CENTURY = 36525.0;
    const JulianDate tt    = time.julianDate(TimeScale::TT);
    const double     t     = (tt.day - J2000 + tt.fraction) / CENTURY;
    const double     elongation = eraFad03(t), node = eraFaom03(t);
    const double     s = eraFaf03(t) + node, h = s - elongation;
    // Days begin at midnight, the mean Sun is then 180 degrees from the meridian of Greenwich.
    const double     tau = 2.0 * PI * time.julianDate(TimeScale::UT1).fraction - elongation;
    return {tau, s, h, s - eraFal03(t), -node, h - eraFalp03(t)};
}

TideRaisers tideRaisers(const SkyTime& time, const EarthOrientation& earth)
{
    const Eigen::Matrix3d R = earth.toEarth(time);
    return {R * earth.moon(time), R * earth.sun(time), doodsonArguments(time)};
}

SolidTide::SolidTide(const GeodPoint& place)
{
    const EcefPoint p = geod2ecef(place, loki::math::makeEllipsoid(loki::math::EllipsoidModel::WGS84));
    m_direction       = Eigen::Vector3d(p.x, p.y, p.z).normalized();
    m_sinLat          = m_direction.z();
    m_cosLat          = m_direction.head<2>().norm();
    m_lon             = place.lon * PI / 180.0;
    const double   sl = std::sin(m_lon), cl = std::cos(m_lon);
    Eigen::Matrix3d local;      // geocentric east, north, up in columns
    local.col(0) << -sl, cl, 0.0;
    local.col(1) << -m_sinLat * cl, -m_sinLat * sl, m_cosLat;
    local.col(2) << m_cosLat * cl, m_cosLat * sl, m_sinLat;
    m_direction = local.col(2);     // defined also at the poles
    m_toEnu     = ecefEnuRotMat(place.lat, place.lon) * local;
}

Eigen::Vector3d SolidTide::_body(const Eigen::Vector3d& position, double mass) const
{
    const double          distance = position.norm(), ratio = RADIUS / distance;
    const Eigen::Vector3d b        = position / distance;
    const double          force    = mass * RADIUS * ratio * ratio * ratio;
    const double          u        = b.dot(m_direction);        // cosine of the zenith distance
    const double          sl = std::sin(m_lon), cl = std::cos(m_lon);
    // Body in the meridian system of the place: to the place, to the east, to the pole.
    const double          x = b.x() * cl + b.y() * sl, y = b.y() * cl - b.x() * sl, z = b.z();
    const double          sf = m_sinLat, cf = m_cosLat;
    const double          legendre = 1.5 * sf * sf - 0.5;
    const double          h2 = H2 + H2_LATITUDE * legendre, l2 = L2 + L2_LATITUDE * legendre;
    const Eigen::Vector3d side(y, z * cf - x * sf, 0.0);        // horizontal part of b

    // Tides of the degree 2 and 3 in phase.
    Eigen::Vector3d d = (3.0 * l2 * u + ratio * L3 * (7.5 * u * u - 1.5)) * side;
    d.z()             = h2 * (1.5 * u * u - 0.5) + ratio * H3 * (2.5 * u * u * u - 1.5 * u);

    // Delay of the diurnal and the semidiurnal tide.
    const double sin2 = 2.0 * x * y, cos2 = x * x - y * y;     // of twice the difference of longitudes
    d += Eigen::Vector3d(-3.0 * DL_DIURNAL * sf * z * x + -1.5 * DL_SEMIDIURNAL * cf * cos2,
                         3.0 * DL_DIURNAL * (cf * cf - sf * sf) * z * y - 1.5 * DL_SEMIDIURNAL * sf * cf * sin2,
                         3.0 * DH_DIURNAL * sf * cf * z * y + 0.75 * DH_SEMIDIURNAL * cf * cf * sin2);

    // Love number l(1).
    d += Eigen::Vector3d(-3.0 * L1_DIURNAL * sf * (cf * cf - sf * sf) * z * y
                             + 1.5 * L1_SEMIDIURNAL * sf * sf * cf * sin2,
                         -3.0 * L1_DIURNAL * sf * sf * z * x - 1.5 * L1_SEMIDIURNAL * sf * cf * cos2, 0.0);
    return force * d;
}

Eigen::Vector3d SolidTide::_frequency(const std::array<double, 6>& arguments) const
{
    const double    sin2 = 2.0 * m_sinLat * m_cosLat, cos2 = m_cosLat * m_cosLat - m_sinLat * m_sinLat;
    const double    legendre = 1.5 * m_sinLat * m_sinLat - 0.5;
    Eigen::Vector3d d        = Eigen::Vector3d::Zero();
    for (const Correction& k : DIURNAL) {
        const double a = angleOf(k.doodson, arguments) + m_lon, s = std::sin(a), c = std::cos(a);
        d += Eigen::Vector3d(m_sinLat * (k.sideIn * c - k.sideOut * s), cos2 * (k.sideIn * s + k.sideOut * c),
                             sin2 * (k.upIn * s + k.upOut * c));
    }
    for (const Correction& k : LONG_PERIOD) {
        const double a = angleOf(k.doodson, arguments), s = std::sin(a), c = std::cos(a);
        d += Eigen::Vector3d(0.0, sin2 * (k.sideIn * c + k.sideOut * s), legendre * (k.upIn * c + k.upOut * s));
    }
    return d * MM;
}

SolidTideParts SolidTide::movement(const TideRaisers& raisers) const
{
    return {m_toEnu * _body(raisers.moon, MOON_MASS), m_toEnu * _body(raisers.sun, SUN_MASS),
            m_toEnu * _frequency(raisers.arguments)};
}

Eigen::Vector3d SolidTide::permanent() const
{
    const double legendre = 1.5 * m_sinLat * m_sinLat - 0.5;
    const double scale    = std::sqrt(5.0 / (4.0 * PI)) * MEAN_POTENTIAL;
    const double h2 = H2 + H2_LATITUDE * legendre, l2 = L2 + L2_LATITUDE * legendre;
    return m_toEnu * Eigen::Vector3d(0.0, scale * l2 * 3.0 * m_sinLat * m_cosLat, scale * h2 * legendre);
}

} // namespace loki::geodesy
