#include <loki/geodesy/loxodrome.hpp>

#include <loki/core/exceptions.hpp>
#include <loki/geodesy/geodesicLine.hpp>

#include <cmath>
#include <limits>
#include <numbers>

using namespace loki;
using namespace loki::math;

namespace loki::geodesy {

namespace {

constexpr double DEG2RAD     = std::numbers::pi / 180.0;
constexpr double FULL_CIRCLE = 360.0;
constexpr double POLE        = 90.0;
constexpr double SHORT_ARC   = 1.0e-3;    // [rad]; Simpson's rule is exact to 1e-13 below it

// Both functions take the difference of the latitudes, not the second latitude: for a
// line close to a parallel the difference would lose its digits in the sum.

/// Difference of the isometric latitudes.
double isometricDifference(double lat1, double dLat, const Ellipsoid& ell)
{
    const double d = 2.0 * std::cos(lat1 + dLat / 2.0) * std::sin(dLat / 2.0);
    const double p = std::sin(lat1) * std::sin(lat1 + dLat);
    return std::atanh(d / (1.0 - p)) - ell.e * std::atanh(ell.e * d / (1.0 - ell.eSq * p));
}

/// Mean radius of curvature of a short arc of the meridian (Simpson's rule) [m].
double meanRadius(double lat1, double dLat, const Ellipsoid& ell)
{
    return (ell.M(lat1) + 4.0 * ell.M(lat1 + dLat / 2.0) + ell.M(lat1 + dLat)) / 6.0;
}

/// Arc of the meridian [m].
double meridianArc(double lat1Deg, double lat2Deg, const Ellipsoid& ell)
{
    const double dLat = (lat2Deg - lat1Deg) * DEG2RAD;
    if (std::abs(dLat) < SHORT_ARC) return dLat * meanRadius(lat1Deg * DEG2RAD, dLat, ell);
    // A geodesic between two points of one meridian is the meridian.
    return std::copysign(geodesicInverse(lat1Deg, 0.0, lat2Deg, 0.0, ell).distance, dLat);
}

/// Difference of the latitudes [rad] for an arc of the meridian [m].
double latitudeDifference(double lat1Deg, double arc, const Ellipsoid& ell)
{
    const double lat1 = lat1Deg * DEG2RAD;
    double       dLat = arc / ell.M(lat1);
    if (std::abs(dLat) >= SHORT_ARC) {
        return (geodesicDirect(lat1Deg, 0.0, 0.0, arc, ell).lat2 - lat1Deg) * DEG2RAD;
    }
    // The radius changes by less than 1e-5 over the arc, each step adds five digits.
    for (int i = 0; i < 3; ++i) dLat = arc / meanRadius(lat1, dLat, ell);
    return dLat;
}

} // namespace

Loxodrome::Loxodrome(double lat1Deg, double lon1Deg, double lat2Deg, double lon2Deg,
                     const Ellipsoid& ell)
    : m_ell(ell)
    , m_lat1(lat1Deg)
    , m_lon1(lon1Deg)
    , m_lat2(lat2Deg)
{
    if (!(std::abs(lat1Deg) <= 90.0) || !(std::abs(lat2Deg) <= 90.0) || !std::isfinite(lon1Deg)
        || !std::isfinite(lon2Deg)) {
        throw DataException("Loxodrome: the coordinates are not points on the Earth.");
    }
    m_dLon        = std::remainder(lon2Deg - lon1Deg, FULL_CIRCLE) * DEG2RAD;
    m_meridianArc = meridianArc(lat1Deg, lat2Deg, ell);
    if (lat1Deg == lat2Deg) {                                       // along the parallel
        const double lat = lat1Deg * DEG2RAD;
        m_dPsi       = 0.0;
        m_length     = std::abs(m_dLon) * ell.N(lat) * std::cos(lat);
    } else {
        // A pole is infinitely far on the Mercator map: the line to it is a meridian.
        const bool pole = std::abs(lat1Deg) == POLE || std::abs(lat2Deg) == POLE;
        m_dPsi   = pole ? std::copysign(std::numeric_limits<double>::infinity(), lat2Deg - lat1Deg)
                        : isometricDifference(lat1Deg * DEG2RAD, (lat2Deg - lat1Deg) * DEG2RAD, ell);
        m_length = std::abs(m_meridianArc) * std::hypot(1.0, m_dLon / m_dPsi);
    }
    m_azimuthDeg = std::atan2(m_dLon, m_dPsi) / DEG2RAD;
    if (m_azimuthDeg < 0.0) m_azimuthDeg += FULL_CIRCLE;
}

LoxodromePoint Loxodrome::point(double share) const
{
    if (!(share >= 0.0 && share <= 1.0)) {
        throw DataException("Loxodrome: the part of the length must be between 0 and 1.");
    }
    double lat = m_lat1;
    double part = share;                    // of the difference of the longitudes
    if (std::abs(m_lat1) == POLE) {
        lat  = m_lat1 + latitudeDifference(m_lat1, share * m_meridianArc, m_ell) / DEG2RAD;
        part = 1.0;                         // the meridian of the end point
    } else if (m_lat1 != m_lat2) {
        // Equal parts of the length are equal parts of the meridian arc.
        const double dLat = latitudeDifference(m_lat1, share * m_meridianArc, m_ell);
        lat  = share < 1.0 ? m_lat1 + dLat / DEG2RAD : m_lat2;
        part = share < 1.0 ? isometricDifference(m_lat1 * DEG2RAD, dLat, m_ell) / m_dPsi : 1.0;
    }
    return {lat, std::remainder(m_lon1 + part * m_dLon / DEG2RAD, FULL_CIRCLE)};
}

} // namespace loki::geodesy
