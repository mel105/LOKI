#include <loki/geodesy/sunPosition.hpp>

#include <loki/core/exceptions.hpp>
#include <loki/geodesy/coordTransform.hpp>

#include <erfa.h>

#include <algorithm>
#include <cmath>
#include <numbers>

using namespace loki;

namespace loki::geodesy {

namespace {

constexpr double PI        = std::numbers::pi;
constexpr double TWO_PI    = 2.0 * PI;
constexpr double TO_DEG    = 180.0 / PI;
constexpr double DAY       = 86400.0;
constexpr double AU        = 149597870700.0;    // m
constexpr double LIGHT     = 299792458.0;       // m/s
constexpr double ROTATION  = 7.292115e-5;       // rad/s
constexpr double SUN_RADIUS = 695700000.0;      // m, IAU 2015
constexpr int    POINTS    = 6;                 // of the interpolation
constexpr double TOLERANCE = 1.0 / 24.0;        // day

double positive(double angle)
{
    const double a = std::fmod(angle, TWO_PI);
    return a < 0.0 ? a + TWO_PI : a;
}

/// Into (-pi, pi].
double centred(double angle) { return PI - positive(PI - angle); }

/// Apparent vector to the Sun from the centre of the Earth [au], true equator and equinox of date.
Eigen::Vector4d exactNode(const SkyTime& time)
{
    const JulianDate tt = time.julianDate(TimeScale::TT);
    double           helio[2][3], bary[2][3];
    eraEpv00(tt.day, tt.fraction, helio, bary);

    Eigen::Vector3d sun, speed;
    for (int i = 0; i < 3; ++i) sun[i] = -helio[0][i];
    // The Sun is seen where it was when the light left it; it moves around the barycentre.
    const double light = sun.norm() * AU / LIGHT / DAY;
    for (int i = 0; i < 3; ++i) {
        sun[i] -= light * (bary[1][i] - helio[1][i]);
        speed[i] = bary[1][i] * AU / DAY / LIGHT;
    }
    const double distance = sun.norm();
    double       direction[3], velocity[3], seen[3], matrix[3][3];
    for (int i = 0; i < 3; ++i) {
        direction[i] = sun[i] / distance;
        velocity[i]  = speed[i];
    }
    eraAb(direction, velocity, distance, std::sqrt(1.0 - speed.squaredNorm()), seen);
    eraPnm06a(tt.day, tt.fraction, matrix);
    eraRxp(matrix, seen, seen);
    return {seen[0] * distance, seen[1] * distance, seen[2] * distance, eraEe06a(tt.day, tt.fraction)};
}

double trueObliquity(const SkyTime& time)
{
    const JulianDate tt = time.julianDate(TimeScale::TT);
    double           psi = 0.0, eps = 0.0;
    eraNut06a(tt.day, tt.fraction, &psi, &eps);
    return eraObl06(tt.day, tt.fraction) + eps;
}

} // namespace

SunEphemeris::SunEphemeris(const SkyTime& first, const SkyTime& last)
{
    const double days = last.secondsSince(first) / DAY;
    if (!(days >= 0.0)) throw DataException("SunEphemeris: the end is before the beginning.");
    const int margin = POINTS / 2;
    // Near 1972 the nodes cannot begin earlier, so the margin is taken from the other side.
    SkyTime start = first;
    for (int k = margin; k > 0; --k) {
        try {
            start = first.plusSeconds(-k * DAY);
            break;
        } catch (const DataException&) {
            continue;
        }
    }
    m_first         = start;
    const int count = static_cast<int>(std::ceil(last.secondsSince(start) / DAY)) + margin + 1;
    for (int i = 0; i < std::max(count, POINTS); ++i) m_nodes.push_back(exactNode(m_first.plusSeconds(i * DAY)));
}

SunEphemeris::Node SunEphemeris::_at(const SkyTime& time) const
{
    const double at   = time.secondsSince(m_first) / DAY;
    const int    size = static_cast<int>(m_nodes.size());
    if (!(at >= -TOLERANCE && at <= size - 1 + TOLERANCE)) {
        throw DataException("SunEphemeris: the time is outside the prepared interval.");
    }
    const int from = std::clamp(static_cast<int>(std::floor(at)) - POINTS / 2 + 1, 0, size - POINTS);
    Node      sum  = Node::Zero();
    for (int i = 0; i < POINTS; ++i) {      // Lagrange
        double w = 1.0;
        for (int k = 0; k < POINTS; ++k) {
            if (k != i) w *= (at - from - k) / (i - k);
        }
        sum += w * m_nodes[static_cast<std::size_t>(from + i)];
    }
    return sum;
}

SunCoordinates SunEphemeris::coordinates(const SkyTime& time) const
{
    const Node      n   = _at(time);
    const double    eps = trueObliquity(time);
    SunCoordinates  c;
    c.distanceAu        = n.head<3>().norm();
    c.rightAscension    = positive(std::atan2(n[1], n[0]));
    c.declination       = std::atan2(n[2], std::hypot(n[0], n[1]));
    c.eclipticLongitude = positive(std::atan2(n[1] * std::cos(eps) + n[2] * std::sin(eps), n[0]));
    // Hour angles at Greenwich: of the Sun, and of the mean Sun, which is UT1 without 12 hours.
    const double apparent = time.meanSiderealTime() + n[3] - c.rightAscension;
    const double mean     = TWO_PI * time.julianDate(TimeScale::UT1).fraction - PI;
    c.equationOfTime      = centred(apparent - mean) / TWO_PI * DAY;
    return c;
}

SunInSky SunEphemeris::inSky(const SkyTime& time, const SkySite& site) const
{
    const Node      n  = _at(time);
    const double    st = time.meanSiderealTime() + n[3];
    const double    cs = std::cos(st), ss = std::sin(st);
    Eigen::Vector3d sun(cs * n[0] + ss * n[1], -ss * n[0] + cs * n[1], n[2]);   // fixed to the Earth
    sun *= AU;

    static const loki::math::Ellipsoid ellipsoid = loki::math::makeEllipsoid(loki::math::EllipsoidModel::GRS80);
    const EcefPoint p = geod2ecef({site.latitude * TO_DEG, site.longitude * TO_DEG, site.height}, ellipsoid);
    const Eigen::Vector3d view     = sun - Eigen::Vector3d(p.x, p.y, p.z);
    const double          distance = view.norm();
    // Aberration by the rotation of the Earth, up to 0.3 arcsec.
    const Eigen::Vector3d seen = view / distance + ROTATION / LIGHT * Eigen::Vector3d(-p.y, p.x, 0.0);

    const double sinB = std::sin(site.latitude), cosB = std::cos(site.latitude);
    const double sinL = std::sin(site.longitude), cosL = std::cos(site.longitude);
    const double east  = -sinL * seen.x() + cosL * seen.y();
    const double out   = cosL * seen.x() + sinL * seen.y();
    const double north = -sinB * out + cosB * seen.z();
    const double up    = cosB * out + sinB * seen.z();

    SunInSky s;
    s.azimuth      = positive(std::atan2(east, north));
    s.elevation    = std::atan2(up, std::hypot(east, north));
    s.hourAngle    = centred(std::atan2(-east, out));
    s.semidiameter = std::asin(SUN_RADIUS / distance);
    return s;
}

std::vector<SkyTime> seasons(int year)
{
    std::vector<SkyTime> out;
    for (int k = 0; k < 4; ++k) {
        SkyTime t(CalendarTime{year, 3 * (k + 1), 21, 0, 0, 0.0}, TimeScale::UTC);
        for (int i = 0; i < 6; ++i) {
            const SunEphemeris sun(t, t);
            const double       rest = centred(0.5 * PI * k - sun.coordinates(t).eclipticLongitude);
            constexpr double   YEAR = 365.2422 * DAY;
            t = t.plusSeconds(rest / TWO_PI * YEAR);
            if (std::abs(rest) < 1.0e-9) break;
        }
        out.push_back(t);
    }
    return out;
}

} // namespace loki::geodesy
