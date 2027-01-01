#include <loki/geodesy/orbitElements.hpp>

#include "egm2008Table.hpp"

#include <loki/core/exceptions.hpp>

#include <algorithm>
#include <cmath>
#include <numbers>

using namespace loki;

namespace loki::geodesy {

namespace {

constexpr double PI     = std::numbers::pi;
constexpr double TWO_PI = 2.0 * PI;
constexpr double NO_ANGLE = 1.0e-11;    // smaller eccentricity or inclination = circle, equator

static_assert(EARTH_GM == EGM2008_GM);

double positive(double angle)
{
    const double a = std::fmod(angle, TWO_PI);
    return a < 0.0 ? a + TWO_PI : a;
}

void requireEllipse(double eccentricity)
{
    if (!(eccentricity >= 0.0 && eccentricity < 1.0)) {
        throw DataException("The orbit is not an ellipse: the eccentricity must be in [0, 1).");
    }
}

/// Angle from a to b counted around the axis.
double angleAround(const Eigen::Vector3d& a, const Eigen::Vector3d& b, const Eigen::Vector3d& axis)
{
    return positive(std::atan2(axis.dot(a.cross(b)), a.dot(b)));
}

} // namespace

AnomalyKind anomalyFromString(const std::string& text)
{
    if (text == "mean") return AnomalyKind::MEAN;
    if (text == "true") return AnomalyKind::TRUE;
    if (text == "eccentric") return AnomalyKind::ECCENTRIC;
    throw ConfigException("Unknown anomaly '" + text + "'. Use mean, true or eccentric.");
}

double eccentricAnomaly(double meanAnomaly, double e)
{
    requireEllipse(e);
    const double M = std::remainder(meanAnomaly, TWO_PI);
    // The root lies between these limits; Newton steps that leave them are replaced by halving.
    double low = std::min(M, 0.0) - e, high = std::max(M, 0.0) + e;
    double E   = M + e * std::sin(M);
    constexpr int MAX_STEPS = 100;
    for (int i = 0; i < MAX_STEPS; ++i) {
        const double f = E - e * std::sin(E) - M;
        (f > 0.0 ? high : low) = E;
        double next = E - f / (1.0 - e * std::cos(E));
        if (!(next >= low && next <= high)) next = 0.5 * (low + high);
        const double step = std::abs(next - E);
        E = next;
        if (step < 1.0e-15 * std::max(1.0, std::abs(E))) break;
    }
    return E + (meanAnomaly - M);
}

double convertAnomaly(double anomaly, double e, AnomalyKind from, AnomalyKind to)
{
    requireEllipse(e);
    if (from == to) return positive(anomaly);
    const double root = std::sqrt((1.0 - e) * (1.0 + e));
    double       E    = anomaly;
    if (from == AnomalyKind::MEAN) E = eccentricAnomaly(anomaly, e);
    if (from == AnomalyKind::TRUE) E = std::atan2(root * std::sin(anomaly), e + std::cos(anomaly));
    if (to == AnomalyKind::ECCENTRIC) return positive(E);
    if (to == AnomalyKind::MEAN) return positive(E - e * std::sin(E));
    return positive(std::atan2(root * std::sin(E), std::cos(E) - e));
}

OrbitState stateFromElements(const OrbitElements& el, double gm)
{
    const double a = el.semiMajorAxis, e = el.eccentricity;
    if (!(a > 0.0) || !std::isfinite(a)) throw DataException("The semi-major axis of the orbit must be positive.");
    const double E  = eccentricAnomaly(el.meanAnomaly, e);
    const double b  = a * std::sqrt((1.0 - e) * (1.0 + e));
    const double dE = std::sqrt(gm / a) / (a * (1.0 - e * std::cos(E)));
    const Eigen::Matrix3d turn = (Eigen::AngleAxisd(el.node, Eigen::Vector3d::UnitZ())
                                  * Eigen::AngleAxisd(el.inclination, Eigen::Vector3d::UnitX())
                                  * Eigen::AngleAxisd(el.perigee, Eigen::Vector3d::UnitZ())).toRotationMatrix();
    OrbitState s;
    s.position = turn * Eigen::Vector3d(a * (std::cos(E) - e), b * std::sin(E), 0.0);
    s.velocity = turn * Eigen::Vector3d(-a * std::sin(E) * dE, b * std::cos(E) * dE, 0.0);
    return s;
}

OrbitElements elementsFromState(const OrbitState& s, double gm)
{
    const double r = s.position.norm(), v2 = s.velocity.squaredNorm();
    const Eigen::Vector3d h = s.position.cross(s.velocity);
    if (!(r > 0.0) || !(h.norm() > 0.0)) throw DataException("The position and velocity do not give an orbit.");
    const double energy = 0.5 * v2 - gm / r;
    if (!(energy < 0.0)) throw DataException("The satellite is too fast for an orbit, it leaves the Earth.");

    OrbitElements         el;
    const Eigen::Vector3d axis  = h.normalized();
    const double          along = s.position.dot(s.velocity);
    el.semiMajorAxis            = -0.5 * gm / energy;
    // e cos E and e sin E keep their digits for an almost circular orbit.
    const double eCos = 1.0 - r / el.semiMajorAxis;
    const double eSin = along / std::sqrt(gm * el.semiMajorAxis);
    el.eccentricity   = std::hypot(eCos, eSin);
    requireEllipse(el.eccentricity);
    el.inclination = std::atan2(std::hypot(h.x(), h.y()), h.z());

    Eigen::Vector3d toNode(-h.y(), h.x(), 0.0);
    if (toNode.norm() < NO_ANGLE * h.norm()) toNode = Eigen::Vector3d::UnitX();
    toNode.normalize();
    el.node = positive(std::atan2(toNode.y(), toNode.x()));
    const double latitude = angleAround(toNode, s.position, axis);      // from the node to the satellite
    if (el.eccentricity < NO_ANGLE) {
        el.eccentricity = 0.0;
        el.meanAnomaly  = latitude;
        return el;
    }
    const double E  = std::atan2(eSin, eCos);
    const double nu = convertAnomaly(E, el.eccentricity, AnomalyKind::ECCENTRIC, AnomalyKind::TRUE);
    el.perigee      = positive(latitude - nu);
    el.meanAnomaly  = positive(E - eSin);
    return el;
}

double meanMotion(const OrbitElements& el, double gm)
{
    return std::sqrt(gm / el.semiMajorAxis) / el.semiMajorAxis;
}

double orbitPeriod(const OrbitElements& el, double gm) { return TWO_PI / meanMotion(el, gm); }

OrbitElements movedAlong(const OrbitElements& el, double seconds, double gm)
{
    OrbitElements out = el;
    out.meanAnomaly   = positive(el.meanAnomaly + std::remainder(meanMotion(el, gm) * seconds, TWO_PI));
    return out;
}

OrbitPrecession flatteningPrecession(const OrbitElements& el)
{
    const double j2   = -std::sqrt(5.0) * EGM2008_TERMS.front().c;
    const double p    = el.semiMajorAxis * (1.0 - el.eccentricity * el.eccentricity);
    const double size = 1.5 * j2 * meanMotion(el) * std::pow(EGM2008_RADIUS / p, 2);
    const double c    = std::cos(el.inclination);
    return {-size * c, 0.5 * size * (5.0 * c * c - 1.0)};
}

} // namespace loki::geodesy
