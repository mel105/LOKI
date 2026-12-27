#include <loki/geodesy/mapProjection.hpp>

#include <loki/core/exceptions.hpp>

#include <algorithm>
#include <cmath>
#include <complex>
#include <numbers>
#include <utility>

using namespace loki;
using namespace loki::math;

namespace loki::geodesy {

namespace {

constexpr double DEG2RAD         = std::numbers::pi / 180.0;
constexpr double RAD2DEG         = 180.0 / std::numbers::pi;
constexpr double FULL_CIRCLE     = 360.0;
constexpr double MAX_LATITUDE    = 89.99;   // [deg]; the longitude has no meaning at a pole
constexpr double MAX_TM_WIDTH    = 40.0;    // [deg] from the central meridian
constexpr double MIN_CONE        = 1.0e-6;  // smaller: the cone is a cylinder
constexpr double MIN_ANTIPODE    = 1.0e-6;  // 1 + cos of the distance from the LAEA origin
constexpr double POLAR_COSINE    = 1.0e-9;
constexpr double TOLERANCE       = 1.0e-15;
constexpr int    MAX_ITERATIONS  = 20;

constexpr int    UTM_ZONES          = 60;
constexpr double UTM_ZONE_WIDTH     = 6.0;
constexpr double UTM_SCALE          = 0.9996;
constexpr double UTM_FALSE_EASTING  = 500000.0;
constexpr double UTM_SOUTH_NORTHING = 10000000.0;

constexpr double KROVAK_LAT0      = 49.5;                                  // [deg]
constexpr double KROVAK_LON0      = 24.0 + 50.0 / 60.0;                    // 42 deg 30' from Ferro
constexpr double KROVAK_POLE      = 30.0 + 17.0 / 60.0 + 17.30311 / 3600.0; // colatitude [deg]
constexpr double KROVAK_PARALLEL  = 78.5;                                  // [deg]
constexpr double KROVAK_SCALE     = 0.9999;
constexpr double KROVAK_MAX_WIDTH = 30.0;                                  // [deg] of longitude

using Complex = std::complex<double>;

/// Krueger series: zeta = zeta' + sum alpha_j sin(2 j zeta'), and its derivative.
template <std::size_t N>
std::pair<Complex, Complex> kruegerSeries(const std::array<double, N>& alpha, Complex z)
{
    Complex value = z;
    Complex slope = 1.0;
    for (std::size_t j = 0; j < N; ++j) {
        const double k = 2.0 * static_cast<double>(j + 1);
        value += alpha[j] * std::sin(k * z);
        slope += k * alpha[j] * std::cos(k * z);
    }
    return {value, slope};
}

} // namespace

int utmZone(double latDeg, double lonDeg)
{
    const double lon  = std::remainder(lonDeg, FULL_CIRCLE);
    const int    zone = std::min(UTM_ZONES,
                                 static_cast<int>(std::floor((lon + 180.0) / UTM_ZONE_WIDTH)) + 1);
    if (latDeg >= 56.0 && latDeg < 64.0 && lon >= 3.0 && lon < 12.0) return 32;    // Norway
    if (latDeg >= 72.0 && latDeg <= 84.0 && lon >= 0.0 && lon < 42.0) {            // Svalbard
        return lon < 9.0 ? 31 : lon < 21.0 ? 33 : lon < 33.0 ? 35 : 37;
    }
    return zone;
}

ProjectionParameters utmParameters(int zone, bool south)
{
    if (zone < 1 || zone > UTM_ZONES) {
        throw ConfigException("UTM zone must be 1 - 60, got " + std::to_string(zone) + ".");
    }
    ProjectionParameters p;
    p.type          = ProjectionType::TRANSVERSE_MERCATOR;
    p.name          = "UTM " + std::to_string(zone) + (south ? "S" : "N");
    p.lon0          = UTM_ZONE_WIDTH * zone - 183.0;
    p.k0            = UTM_SCALE;
    p.falseEasting  = UTM_FALSE_EASTING;
    p.falseNorthing = south ? UTM_SOUTH_NORTHING : 0.0;
    return p;
}

ProjectionParameters krovakParameters()
{
    ProjectionParameters p;
    p.type = ProjectionType::KROVAK;
    p.name = "Krovak";
    p.lat0 = KROVAK_LAT0;
    p.lon0 = KROVAK_LON0;
    p.k0   = KROVAK_SCALE;
    return p;
}

// -----------------------------------------------------------------------------
//  Constants
// -----------------------------------------------------------------------------

MapProjection::MapProjection(ProjectionParameters parameters, const Ellipsoid& ellipsoid)
    : m_par(std::move(parameters))
    , m_ell(ellipsoid)
{
    const double limit = m_par.type == ProjectionType::LAMBERT_AZIMUTHAL ? 90.0 : MAX_LATITUDE;
    if (!(std::abs(m_par.lat0) <= limit) || !(std::abs(m_par.lon0) <= 180.0)) {
        throw ConfigException("Projection " + m_par.name + ": the origin is out of range.");
    }
    const double lat0 = m_par.lat0 * DEG2RAD;

    if (m_par.type == ProjectionType::TRANSVERSE_MERCATOR) {
        if (!(m_par.k0 > 0.0)) {
            throw ConfigException("Projection " + m_par.name + ": the scale must be positive.");
        }
        const double n  = m_ell.f / (2.0 - m_ell.f);
        const double n2 = n * n, n3 = n2 * n, n4 = n3 * n, n5 = n4 * n, n6 = n5 * n;
        // Karney (2011), equation 35.
        m_alpha = {
            n / 2.0 - 2.0 / 3.0 * n2 + 5.0 / 16.0 * n3 + 41.0 / 180.0 * n4
                - 127.0 / 288.0 * n5 + 7891.0 / 37800.0 * n6,
            13.0 / 48.0 * n2 - 3.0 / 5.0 * n3 + 557.0 / 1440.0 * n4 + 281.0 / 630.0 * n5
                - 1983433.0 / 1935360.0 * n6,
            61.0 / 240.0 * n3 - 103.0 / 140.0 * n4 + 15061.0 / 26880.0 * n5
                + 167603.0 / 181440.0 * n6,
            49561.0 / 161280.0 * n4 - 179.0 / 168.0 * n5 + 6601661.0 / 7257600.0 * n6,
            34729.0 / 80640.0 * n5 - 3418889.0 / 1995840.0 * n6,
            212378941.0 / 319334400.0 * n6};
        m_radius = m_par.k0 * m_ell.a / (1.0 + n) * (1.0 + n2 / 4.0 + n4 / 64.0 + n6 / 256.0);
        m_xi0    = kruegerSeries(m_alpha, std::atan(std::sinh(_isometricLatitude(lat0))))
                       .first.real();
    } else if (m_par.type == ProjectionType::LAMBERT_CONIC) {
        if (!(std::abs(m_par.lat1) <= MAX_LATITUDE) || !(std::abs(m_par.lat2) <= MAX_LATITUDE)) {
            throw ConfigException("Projection " + m_par.name
                                  + ": a standard parallel is out of range.");
        }
        const double lat1 = m_par.lat1 * DEG2RAD;
        const double lat2 = m_par.lat2 * DEG2RAD;
        const double m1   = _conicScaleBase(lat1);
        const double psi1 = _isometricLatitude(lat1);
        m_n = m_par.lat1 == m_par.lat2
                  ? std::sin(lat1)
                  : std::log(m1 / _conicScaleBase(lat2)) / (_isometricLatitude(lat2) - psi1);
        if (!(std::abs(m_n) > MIN_CONE)) {
            throw ConfigException("Projection " + m_par.name + ": the standard parallels must not "
                                  "be symmetric about the equator.");
        }
        m_aF   = m_ell.a * m1 / m_n * std::exp(m_n * psi1);
        m_rho0 = m_aF * std::exp(-m_n * _isometricLatitude(lat0));
    } else if (m_par.type == ProjectionType::KROVAK) {
        const double c2     = std::cos(lat0) * std::cos(lat0);
        const double sphere = std::sqrt(m_ell.M(lat0) * m_ell.N(lat0));
        const double cone   = KROVAK_PARALLEL * DEG2RAD;
        m_sphereB     = std::sqrt(1.0 + m_ell.ePrimeSq * c2 * c2);
        m_sphereShift = std::atanh(std::sin(lat0) / m_sphereB) - m_sphereB * _isometricLatitude(lat0);
        m_n           = std::sin(cone);
        m_coneIso     = std::atanh(m_n);
        m_rho0        = m_par.k0 * sphere / std::tan(cone);
    } else {
        m_qPole    = _authalicQ(0.5 * std::numbers::pi);
        m_radius   = m_ell.a * std::sqrt(0.5 * m_qPole);
        m_sinBeta0 = std::clamp(_authalicQ(lat0) / m_qPole, -1.0, 1.0);
        m_cosBeta0 = std::sqrt((1.0 - m_sinBeta0) * (1.0 + m_sinBeta0));
        // At a pole both terms vanish and their ratio is one.
        m_d = std::cos(lat0) < POLAR_COSINE
                  ? 1.0
                  : m_ell.a * _conicScaleBase(lat0) / (m_radius * m_cosBeta0);
    }
}

// -----------------------------------------------------------------------------
//  Auxiliary latitudes
// -----------------------------------------------------------------------------

double MapProjection::_longitudeDifference(double lonDeg) const
{
    return std::remainder(lonDeg - m_par.lon0, FULL_CIRCLE) * DEG2RAD;
}

double MapProjection::_isometricLatitude(double lat) const
{
    return std::asinh(std::tan(lat)) - m_ell.e * std::atanh(m_ell.e * std::sin(lat));
}

double MapProjection::_latitudeFromIsometric(double psi) const
{
    double lat = std::atan(std::sinh(psi));
    for (int i = 0; i < MAX_ITERATIONS; ++i) {
        const double next =
            std::atan(std::sinh(psi + m_ell.e * std::atanh(m_ell.e * std::sin(lat))));
        const bool done = std::abs(next - lat) < TOLERANCE;
        lat = next;
        if (done) break;
    }
    return lat;
}

double MapProjection::_authalicQ(double lat) const
{
    const double s = std::sin(lat);
    return (1.0 - m_ell.eSq)
           * (s / (1.0 - m_ell.eSq * s * s) + std::atanh(m_ell.e * s) / m_ell.e);
}

double MapProjection::_latitudeFromAuthalicQ(double q) const
{
    double lat = std::asin(std::clamp(q / m_qPole, -1.0, 1.0));
    for (int i = 0; i < MAX_ITERATIONS; ++i) {
        const double c = std::cos(lat);
        if (c < POLAR_COSINE) break;
        const double w2   = 1.0 - m_ell.eSq * std::sin(lat) * std::sin(lat);
        const double step = (q - _authalicQ(lat)) * w2 * w2 / (2.0 * (1.0 - m_ell.eSq) * c);
        lat += step;
        if (std::abs(step) < TOLERANCE) break;
    }
    return lat;
}

double MapProjection::_conicScaleBase(double lat) const
{
    return std::cos(lat) / m_ell.W(lat);
}

// -----------------------------------------------------------------------------
//  Projections: position and derivatives by latitude and longitude [rad]
// -----------------------------------------------------------------------------

MapProjection::Projected MapProjection::_transverseMercator(double lat, double dLon) const
{
    const double psi = _isometricLatitude(lat);
    const double c   = std::cos(dLon);
    const double t   = std::sinh(psi);
    const Complex sphere(std::atan2(t, c), std::asinh(std::sin(dLon) / std::hypot(t, c)));
    const auto [zeta, slope] = kruegerSeries(m_alpha, sphere);

    // The map is an analytic function of psi + i dLon, its sphere part is the
    // Gudermannian function with the derivative cos(sphere).
    const Complex d      = m_radius * slope * std::cos(sphere);
    const double  dPsi   = m_ell.M(lat) / m_ell.parallelRadius(lat);
    Projected p;
    p.x = m_radius * zeta.imag();
    p.y = m_radius * (zeta.real() - m_xi0);
    p.jacobian << d.imag() * dPsi, d.real(),
                  d.real() * dPsi, -d.imag();
    return p;
}

MapProjection::Projected MapProjection::_lambertConic(double lat, double dLon) const
{
    const double rho   = m_aF * std::exp(-m_n * _isometricLatitude(lat));
    const double s     = std::sin(m_n * dLon);
    const double c     = std::cos(m_n * dLon);
    const double dRho  = -m_n * rho * m_ell.M(lat) / m_ell.parallelRadius(lat);
    Projected p;
    p.x = rho * s;
    p.y = m_rho0 - rho * c;
    p.jacobian << dRho * s, m_n * rho * c,
                 -dRho * c, m_n * rho * s;
    return p;
}

MapProjection::Projected MapProjection::_lambertAzimuthal(double lat, double dLon) const
{
    const double sinBeta = std::clamp(_authalicQ(lat) / m_qPole, -1.0, 1.0);
    const double cosBeta = std::sqrt((1.0 - sinBeta) * (1.0 + sinBeta));
    const double s       = std::sin(dLon);
    const double c       = std::cos(dLon);
    const double g       = 1.0 + m_sinBeta0 * sinBeta + m_cosBeta0 * cosBeta * c;
    if (g < MIN_ANTIPODE) {
        throw DataException("The point is opposite to the origin of " + m_par.name + ".");
    }
    const double k  = std::sqrt(2.0 / g);
    const double u  = cosBeta * s;
    const double v  = m_cosBeta0 * sinBeta - m_sinBeta0 * cosBeta * c;
    const double kx = m_radius * m_d;
    const double ky = m_radius / m_d;

    // Derivatives by the authalic latitude (b) and the longitude (l).
    const double w2     = 1.0 - m_ell.eSq * std::sin(lat) * std::sin(lat);
    const double dBeta  = 2.0 * (1.0 - m_ell.eSq) * std::cos(lat) / (w2 * w2 * m_qPole * cosBeta);
    const double gB     = m_sinBeta0 * cosBeta - m_cosBeta0 * sinBeta * c;
    const double gL     = -m_cosBeta0 * cosBeta * s;
    const double kB     = -0.5 * k * gB / g;
    const double kL     = -0.5 * k * gL / g;
    const double vB     = m_cosBeta0 * cosBeta + m_sinBeta0 * sinBeta * c;
    Projected p;
    p.x = kx * k * u;
    p.y = ky * k * v;
    p.jacobian << kx * (kB * u - k * sinBeta * s) * dBeta, kx * (kL * u + k * cosBeta * c),
                  ky * (kB * v + k * vB) * dBeta,          ky * (kL * v + k * m_sinBeta0 * u);
    return p;
}

MapProjection::Projected MapProjection::_krovak(double lat, double dLon) const
{
    const double sinA = std::sin(KROVAK_POLE * DEG2RAD);
    const double cosA = std::cos(KROVAK_POLE * DEG2RAD);

    // Conformal sphere, longitude to the west.
    const double u    = std::atan(std::sinh(m_sphereB * _isometricLatitude(lat) + m_sphereShift));
    const double v    = -m_sphereB * dLon;
    const double sinU = std::sin(u), cosU = std::cos(u);
    const double sinV = std::sin(v), cosV = std::cos(v);

    // Cartographic latitude (its isometric value t) and longitude d.
    const double sinS  = cosA * sinU + sinA * cosU * cosV;
    const double cosS2 = (1.0 - sinS) * (1.0 + sinS);
    const double t     = std::atanh(sinS);
    const double d     = std::atan2(cosU * sinV, cosA * cosU * cosV - sinA * sinU);

    const double rho   = m_rho0 * std::exp(-m_n * (t - m_coneIso));
    const double sinE  = std::sin(m_n * d);
    const double cosE  = std::cos(m_n * d);

    // Conformal steps: derivatives by the isometric latitude q and by v satisfy
    // the Cauchy-Riemann equations.
    const double tQ = cosU * (cosA * cosU - sinA * sinU * cosV) / cosS2;
    const double tV = -sinA * cosU * sinV / cosS2;
    const double dQ = -tV;
    const double dV = tQ;
    const double qLat = m_sphereB * m_ell.M(lat) / m_ell.parallelRadius(lat);
    const double vLon = -m_sphereB;
    const double k    = m_n * rho;
    Projected p;
    p.x = -rho * sinE;
    p.y = -rho * cosE;
    p.jacobian << k * (sinE * tQ - cosE * dQ) * qLat, k * (sinE * tV - cosE * dV) * vLon,
                  k * (cosE * tQ + sinE * dQ) * qLat, k * (cosE * tV + sinE * dV) * vLon;
    return p;
}

MapProjection::Projected MapProjection::_project(double latDeg, double lonDeg) const
{
    if (!(std::abs(latDeg) <= MAX_LATITUDE) || !std::isfinite(lonDeg)) {
        throw DataException("Latitude " + std::to_string(latDeg) + ", longitude "
                            + std::to_string(lonDeg) + " cannot be projected to " + m_par.name
                            + ".");
    }
    const double lat  = latDeg * DEG2RAD;
    const double dLon = _longitudeDifference(lonDeg);
    switch (m_par.type) {
        case ProjectionType::LAMBERT_AZIMUTHAL: return _lambertAzimuthal(lat, dLon);
        case ProjectionType::LAMBERT_CONIC:     return _lambertConic(lat, dLon);
        case ProjectionType::KROVAK:
            if (std::abs(dLon) > KROVAK_MAX_WIDTH * DEG2RAD || !(lat > 0.0)) {
                throw DataException("Latitude " + std::to_string(latDeg) + ", longitude "
                                    + std::to_string(lonDeg) + " is too far from the area of "
                                    + m_par.name + ".");
            }
            return _krovak(lat, dLon);
        case ProjectionType::TRANSVERSE_MERCATOR: break;
    }
    if (std::abs(dLon) > MAX_TM_WIDTH * DEG2RAD) {
        throw DataException("Longitude " + std::to_string(lonDeg) + " is too far from the central "
                            "meridian " + std::to_string(m_par.lon0) + " of " + m_par.name + ".");
    }
    return _transverseMercator(lat, dLon);
}

// -----------------------------------------------------------------------------
//  Public interface
// -----------------------------------------------------------------------------

MapPoint MapProjection::forward(double latDeg, double lonDeg) const
{
    const Projected p = _project(latDeg, lonDeg);
    return {p.x + m_par.falseEasting, p.y + m_par.falseNorthing};
}

GeodPoint MapProjection::inverse(double easting, double northing) const
{
    const double x = easting - m_par.falseEasting;
    const double y = northing - m_par.falseNorthing;
    const auto   outside = [&] {
        return DataException("Easting " + std::to_string(easting) + ", northing "
                             + std::to_string(northing) + " is outside the map " + m_par.name
                             + ".");
    };
    double lat  = 0.0;
    double dLon = 0.0;

    if (m_par.type == ProjectionType::TRANSVERSE_MERCATOR) {
        const Complex zeta(y / m_radius + m_xi0, x / m_radius);
        if (!(std::abs(zeta.real()) < 0.5 * std::numbers::pi) || !(std::abs(zeta.imag()) < 1.0)) {
            throw outside();
        }
        Complex sphere = zeta;
        for (int i = 0; i < MAX_ITERATIONS; ++i) {
            const auto [value, slope] = kruegerSeries(m_alpha, sphere);
            const Complex step = (zeta - value) / slope;
            sphere += step;
            if (std::abs(step) < TOLERANCE) break;
        }
        const double sh = std::sinh(sphere.imag());
        const double c  = std::cos(sphere.real());
        dLon = std::atan2(sh, c);
        lat  = _latitudeFromIsometric(std::asinh(std::sin(sphere.real()) / std::hypot(sh, c)));
    } else if (m_par.type == ProjectionType::LAMBERT_CONIC) {
        const double sign = m_n > 0.0 ? 1.0 : -1.0;
        const double rho  = sign * std::hypot(x, m_rho0 - y);
        if (!(std::abs(rho) > 0.0) || !std::isfinite(rho)) throw outside();
        dLon = std::atan2(sign * x, sign * (m_rho0 - y)) / m_n;
        if (std::abs(dLon) > std::numbers::pi) throw outside();   // the gap of the unrolled cone
        lat = _latitudeFromIsometric(-std::log(rho / m_aF) / m_n);
    } else if (m_par.type == ProjectionType::KROVAK) {
        const double sinA = std::sin(KROVAK_POLE * DEG2RAD);
        const double cosA = std::cos(KROVAK_POLE * DEG2RAD);
        const double rho  = std::hypot(x, y);
        if (!(rho > 0.0) || !std::isfinite(rho)) throw outside();
        const double d    = std::atan2(-x, -y) / m_n;
        const double s    = std::atan(std::sinh(m_coneIso - std::log(rho / m_rho0) / m_n));
        const double sinS = std::sin(s), cosS = std::cos(s);
        const double sinU = cosA * sinS - sinA * cosS * std::cos(d);
        const double v    = std::atan2(cosS * std::sin(d), sinA * sinS + cosA * cosS * std::cos(d));
        lat  = _latitudeFromIsometric((std::atanh(sinU) - m_sphereShift) / m_sphereB);
        dLon = -v / m_sphereB;
        if (std::abs(dLon) > KROVAK_MAX_WIDTH * DEG2RAD || !(lat > 0.0)) throw outside();
    } else {
        const double u   = x / m_d;
        const double v   = y * m_d;
        const double rho = std::hypot(u, v);
        if (!(rho < 2.0 * m_radius)) throw outside();
        if (rho > 0.0) {
            const double half = std::asin(rho / (2.0 * m_radius));
            const double sinC = std::sin(2.0 * half);
            const double cosC = std::cos(2.0 * half);
            lat  = _latitudeFromAuthalicQ(
                m_qPole * (cosC * m_sinBeta0 + v * sinC * m_cosBeta0 / rho));
            dLon = std::atan2(u * sinC, rho * m_cosBeta0 * cosC - v * m_sinBeta0 * sinC);
        } else {
            lat = m_par.lat0 * DEG2RAD;
        }
    }
    return {lat * RAD2DEG, std::remainder(m_par.lon0 + dLon * RAD2DEG, FULL_CIRCLE), 0.0};
}

Eigen::Matrix2d MapProjection::jacobian(double latDeg, double lonDeg) const
{
    return _project(latDeg, lonDeg).jacobian;
}

ProjectionDistortion MapProjection::distortion(double latDeg, double lonDeg) const
{
    // Derivatives by lengths on the ellipsoid to the north and to the east.
    const double          lat = latDeg * DEG2RAD;
    const Eigen::Matrix2d j   = jacobian(latDeg, lonDeg);
    const Eigen::Vector2d north = j.col(0) / m_ell.M(lat);
    const Eigen::Vector2d east  = j.col(1) / m_ell.parallelRadius(lat);

    // Sum and difference of the singular values; the difference of a conformal map is zero.
    const double sum  = std::hypot(east(0) + north(1), north(0) - east(1));
    const double diff = std::hypot(east(0) - north(1), north(0) + east(1));

    ProjectionDistortion d;
    d.scaleMax       = 0.5 * (sum + diff);
    d.scaleMin       = 0.5 * (sum - diff);
    d.areaScale      = east(0) * north(1) - north(0) * east(1);
    d.angularDeg     = 2.0 * std::asin(std::min(1.0, diff / sum)) * RAD2DEG;
    d.convergenceDeg = std::atan2(-north(0), north(1)) * RAD2DEG;
    return d;
}

} // namespace loki::geodesy
