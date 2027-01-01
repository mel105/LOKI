#include <loki/geodesy/miningSubsidence.hpp>

#include <loki/core/exceptions.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

using namespace loki;

namespace loki::geodesy {

namespace {

constexpr double PI             = std::numbers::pi;
constexpr double STRIP          = 0.1;          // width, share of the radius of influences
constexpr int    MAX_STRIPS     = 1000;
constexpr double ON_LINE        = 1.0e-12;      // distance from a side, share of the radius
constexpr double MAX_PANEL      = 0.5;          // in asinh(position / distance of the side)

// Gauss-Legendre rule with 8 points on [-1, 1], symmetric.
constexpr std::array<double, 4> GAUSS_X{0.183434642495650, 0.525532409916329, 0.796666477413627,
                                        0.960289856497536};
constexpr std::array<double, 4> GAUSS_W{0.362683783378362, 0.313706645877887, 0.222381034453374,
                                        0.101228536290376};

double cross(const Eigen::Vector2d& a, const Eigen::Vector2d& b) { return a.x() * b.y() - a.y() * b.x(); }

/// Twice the area, positive for vertices from x to y.
double doubledArea(const std::vector<Eigen::Vector2d>& p)
{
    double sum = 0.0;
    for (std::size_t i = 1; i + 1 < p.size(); ++i) sum += cross(p[i] - p[0], p[i + 1] - p[0]);
    return sum;
}

/// Part of a polygon where normal * p >= limit. Pieces of a concave one stay joined by a line
/// passed in both directions, which adds nothing to integrals along the sides.
std::vector<Eigen::Vector2d> clip(const std::vector<Eigen::Vector2d>& p, const Eigen::Vector2d& normal,
                                  double limit)
{
    std::vector<Eigen::Vector2d> out;
    for (std::size_t i = 0; i < p.size(); ++i) {
        const Eigen::Vector2d& a  = p[i];
        const Eigen::Vector2d& b  = p[(i + 1) % p.size()];
        const double           da = normal.dot(a) - limit, db = normal.dot(b) - limit;
        if (da >= 0.0) out.push_back(a);
        if ((da >= 0.0) != (db >= 0.0)) out.push_back(a + (b - a) * (da / (da - db)));
    }
    return out;
}

/// Integral of exp(-pi r^2) over the triangle origin, a, b; the side is at the signed distance d.
double influence(double d, double t0, double t1)
{
    const double distance = std::abs(d);
    if (distance <= ON_LINE) return 0.0;
    const double s0    = std::asinh(t0 / distance), s1 = std::asinh(t1 / distance);
    const int    count = std::max(1, static_cast<int>(std::ceil((s1 - s0) / MAX_PANEL)));
    const double half  = 0.5 * (s1 - s0) / count;
    double       sum   = 0.0;
    for (int k = 0; k < count; ++k) {
        const double middle = s0 + (2 * k + 1) * half;
        for (std::size_t j = 0; j < 2 * GAUSS_X.size(); ++j) {
            const std::size_t m = j / 2;
            const double      c = std::cosh(middle + (j % 2 == 0 ? half : -half) * GAUSS_X[m]);
            sum -= GAUSS_W[m] * half * std::expm1(-PI * distance * distance * c * c) / c;
        }
    }
    return std::copysign(sum / (2.0 * PI), d);
}

} // namespace

void GroundState::add(const GroundState& o, double f)
{
    subsidence += f * o.subsidence;
    tilt       += f * o.tilt;
    curvature  += f * o.curvature;
    movement   += f * o.movement;
    strain     += f * o.strain;
}

std::vector<MinedStrip> minedStrips(const MinedPanel& p, const KnotheParameters& rock)
{
    if (p.vertices.size() < 3) throw DataException("The panel '" + p.name + "' needs at least 3 vertices.");
    if (!(p.thickness > 0.0) || !(p.depth > 0.0) || !(p.factor > 0.0 && p.factor <= 1.0)) {
        throw DataException("The panel '" + p.name + "' needs a positive thickness and depth and "
                            "a subsidence factor in (0, 1].");
    }
    if (!(rock.tanBeta > 0.0) || !(rock.horizontalFactor >= 0.0) || !(rock.timeRate >= 0.0)) {
        throw DataException("minedStrips: wrong parameters of the rock mass.");
    }
    if (!(p.end >= p.start)) throw DataException("The panel '" + p.name + "' ends before it starts.");
    MinedStrip whole{p.vertices, p.factor * p.thickness, p.depth / rock.tanBeta, p.start};
    if (doubledArea(whole.vertices) < 0.0) std::reverse(whole.vertices.begin(), whole.vertices.end());
    if (!(p.end > p.start)) return {whole};

    // The face moves from the first side into the panel.
    const Eigen::Vector2d side = p.vertices[1] - p.vertices[0];
    if (!(side.norm() > 0.0)) throw DataException("The panel '" + p.name + "' has a side with no length.");
    Eigen::Vector2d normal = Eigen::Vector2d(-side.y(), side.x()) / side.norm();
    if (doubledArea(p.vertices) < 0.0) normal = -normal;
    double lower = normal.dot(whole.vertices[0]), upper = lower;
    for (const Eigen::Vector2d& v : whole.vertices) {
        lower = std::min(lower, normal.dot(v));
        upper = std::max(upper, normal.dot(v));
    }
    const int count = std::clamp(static_cast<int>(std::ceil((upper - lower) / (STRIP * whole.radius))),
                                 1, MAX_STRIPS);
    const double            step = (upper - lower) / count;
    std::vector<MinedStrip> out;
    for (int i = 0; i < count; ++i) {
        MinedStrip s = whole;
        if (i > 0) s.vertices = clip(s.vertices, normal, lower + i * step);
        if (i + 1 < count) s.vertices = clip(s.vertices, -normal, -(lower + (i + 1) * step));
        if (s.vertices.size() < 3) continue;
        s.time = p.start + (p.end - p.start) * (i + 0.5) / count;
        out.push_back(std::move(s));
    }
    return out;
}

GroundState finalState(const MinedStrip& strip, const Eigen::Vector2d& point, const KnotheParameters& rock)
{
    // Everything in units of the radius of influences.
    const double    r     = strip.radius;
    double          value = 0.0;
    Eigen::Vector2d gradient = Eigen::Vector2d::Zero();
    Eigen::Matrix2d second   = Eigen::Matrix2d::Zero();
    for (std::size_t i = 0; i < strip.vertices.size(); ++i) {
        const Eigen::Vector2d a      = (strip.vertices[i] - point) / r;
        const Eigen::Vector2d b      = (strip.vertices[(i + 1) % strip.vertices.size()] - point) / r;
        const double          length = (b - a).norm();
        if (!(length > 0.0)) continue;
        const Eigen::Vector2d u = (b - a) / length;
        const Eigen::Vector2d n(u.y(), -u.x());             // out of the polygon
        const double          d = cross(a, u), t0 = a.dot(u), t1 = b.dot(u);
        value += influence(d, t0, t1);
        // Moving the point by dp changes the integral by -(integral along the side) * n dp.
        const double height = std::exp(-PI * d * d);
        const double line   = 0.5 * height * (std::erf(std::sqrt(PI) * t1) - std::erf(std::sqrt(PI) * t0));
        gradient -= line * n;
        // d falls by n dp and both t by u dp.
        const double across = 2.0 * PI * d * line;
        const double along  = height * (std::exp(-PI * t0 * t0) - std::exp(-PI * t1 * t1));
        second -= n * (across * n + along * u).transpose();
    }
    GroundState s;
    const double b = rock.horizontalFactor * r;
    s.subsidence = strip.amount * value;
    s.tilt       = strip.amount / r * gradient;
    // Rounding only, the exact matrix is symmetric.
    const Eigen::Matrix2d hessian = strip.amount / (r * r) * 0.5 * (second + second.transpose());
    s.curvature  = hessian;
    s.movement   = b * s.tilt;
    s.strain     = b * hessian;
    return s;
}

double timeShare(const MinedStrip& strip, double time, const KnotheParameters& rock)
{
    if (time < strip.time) return 0.0;
    return rock.timeRate > 0.0 ? -std::expm1(-rock.timeRate * (time - strip.time)) : 1.0;
}

} // namespace loki::geodesy
