#include <loki/geodesy/earthOrientation.hpp>

#include <loki/core/exceptions.hpp>

#include <erfa.h>

#include <algorithm>
#include <cmath>
#include <numbers>

using namespace loki;

namespace loki::geodesy {

namespace {

constexpr double DAY       = 86400.0;
constexpr double STEP      = 3.0 * 3600.0;      // s, between the nodes
constexpr double MAX_DAYS  = 400.0;
constexpr double AU        = 149597870700.0;    // m
constexpr double ROTATION  = 7.292115e-5;       // rad/s
constexpr double TOLERANCE = 1.0e-3;            // of a step
constexpr double EARTH_RADIUS = 6371000.0;      // m, of the shadow
constexpr int    POINTS    = 6;                 // of the interpolation

} // namespace

EarthOrientation::EarthOrientation(const SkyTime& first, const SkyTime& last) : m_first(first)
{
    const double seconds = last.secondsSince(first);
    if (!(seconds >= 0.0)) throw DataException("EarthOrientation: the end is before the beginning.");
    if (seconds > MAX_DAYS * DAY) throw DataException("The orbit can be computed for at most 400 days.");
    m_tai           = first.julianDate(TimeScale::TAI);
    const int count = std::max(POINTS, static_cast<int>(std::ceil(seconds / STEP)) + 1);
    m_nodes.reserve(static_cast<std::size_t>(count));
    for (int i = 0; i < count; ++i) {
        const SkyTime    t  = first.plusSeconds(i * STEP);
        const JulianDate tt = t.julianDate(TimeScale::TT);
        double           helio[2][3], bary[2][3], moon[2][3];
        Node             n;
        eraXys06a(tt.day, tt.fraction, &n[0], &n[1], &n[2]);
        n[3] = t.ut1MinusUtc() - t.taiMinusUtc();
        eraEpv00(tt.day, tt.fraction, helio, bary);
        eraMoon98(tt.day, tt.fraction, moon);
        const PolePosition pole = t.pole();
        n[10] = pole.x;
        n[11] = pole.y;
        for (int k = 0; k < 3; ++k) {
            n[4 + k] = -helio[0][k] * AU;
            n[7 + k] = moon[0][k] * AU;
        }
        m_nodes.push_back(n);
    }
}

EarthOrientation::Node EarthOrientation::_at(const SkyTime& time) const
{
    const double at   = time.secondsSince(m_first) / STEP;
    const int    size = static_cast<int>(m_nodes.size());
    if (!(at >= -TOLERANCE && at <= size - 1 + TOLERANCE)) {
        throw DataException("EarthOrientation: the time is outside the prepared interval.");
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

Eigen::Matrix3d EarthOrientation::toEarth(const SkyTime& time) const
{
    const Node   n = _at(time);
    double       celestial[3][3], result[3][3], pole[3][3];
    const double ut1 = (time.secondsSince(m_first) + n[3]) / DAY;
    eraC2ixys(n[0], n[1], n[2], celestial);
    eraPom00(n[10], n[11], 0.0, pole);
    eraC2tcio(celestial, eraEra00(m_tai.day, m_tai.fraction + ut1), pole, result);
    Eigen::Matrix3d R;
    for (int i = 0; i < 3; ++i) {
        for (int k = 0; k < 3; ++k) R(i, k) = result[i][k];
    }
    return R;
}

// The axis goes through the pole, not through the z axis: that is 3 mm/s at the height of GPS.
Eigen::Vector3d EarthOrientation::_rotation(const SkyTime& time) const
{
    const Node n = _at(time);
    return ROTATION * Eigen::Vector3d(n[10], -n[11], 1.0);
}

OrbitState EarthOrientation::toEarth(const SkyTime& time, const OrbitState& s) const
{
    const Eigen::Matrix3d R = toEarth(time);
    OrbitState            out;
    out.position = R * s.position;
    out.velocity = R * s.velocity - _rotation(time).cross(out.position);
    return out;
}

OrbitState EarthOrientation::toInertial(const SkyTime& time, const OrbitState& s) const
{
    const Eigen::Matrix3d R = toEarth(time).transpose();
    return {R * s.position, R * (s.velocity + _rotation(time).cross(s.position))};
}

Eigen::Vector3d EarthOrientation::sun(const SkyTime& time) const { return _at(time).segment<3>(4); }

Eigen::Vector3d EarthOrientation::moon(const SkyTime& time) const { return _at(time).segment<3>(7); }

bool isSunlit(const Eigen::Vector3d& satellite, const Eigen::Vector3d& sun)
{
    const Eigen::Vector3d direction = (sun - satellite).normalized();
    const double          along     = satellite.dot(direction);
    return along > 0.0 || (satellite - along * direction).norm() > EARTH_RADIUS;
}

double sunlitFraction(const Eigen::Vector3d& satellite, const Eigen::Vector3d& sun)
{
    constexpr double      SUN_RADIUS = 6.957e8;
    const Eigen::Vector3d toSun = sun - satellite;
    // Radii of both discs on the sky and the distance of their centres.
    const double a = std::asin(SUN_RADIUS / toSun.norm());
    const double b = std::asin(std::min(1.0, EARTH_RADIUS / satellite.norm()));
    const double c = std::atan2(toSun.cross(-satellite).norm(), -toSun.dot(satellite));
    if (c >= a + b) return 1.0;
    if (c <= b - a) return 0.0;
    if (c <= a - b) return 1.0 - b * b / (a * a);       // the Earth is the smaller disc
    const double x       = (c * c + a * a - b * b) / (2.0 * c);
    const double y       = std::sqrt(std::max(0.0, a * a - x * x));
    const double covered = a * a * std::acos(std::clamp(x / a, -1.0, 1.0))
                         + b * b * std::acos(std::clamp((c - x) / b, -1.0, 1.0)) - c * y;
    return std::clamp(1.0 - covered / (std::numbers::pi * a * a), 0.0, 1.0);
}

} // namespace loki::geodesy
