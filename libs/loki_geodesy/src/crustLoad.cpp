#include <loki/geodesy/crustLoad.hpp>

#include <loki/core/exceptions.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

using namespace loki;

namespace loki::geodesy {

namespace {

constexpr double ON_LINE   = 1.0e-9;    // distance from a side, share of its distance to the vertices
constexpr double MAX_PANEL = 1.0;       // in asinh(position / distance of the side)

// Gauss-Legendre rule with 8 points on [-1, 1], symmetric.
constexpr std::array<double, 4> GAUSS_X{0.183434642495650, 0.525532409916329, 0.796666477413627,
                                        0.960289856497536};
constexpr std::array<double, 4> GAUSS_W{0.362683783378362, 0.313706645877887, 0.222381034453374,
                                        0.101228536290376};

// Rule of the fifth degree on a triangle (Radon): centre and two triples of points.
constexpr double                CENTRE_W = 0.225;
constexpr std::array<double, 2> TRIPLE_X{0.101286507323456, 0.470142064105115};
constexpr std::array<double, 2> TRIPLE_W{0.125939180544827, 0.132394152788506};
constexpr double                DISTANT = 5.0;      // distance / extent of a load for this rule

double cross(const Eigen::Vector2d& a, const Eigen::Vector2d& b) { return a.x() * b.y() - a.y() * b.x(); }

/**
 * Load far from the point: the integral along the sides would be a small difference of large
 * numbers, so the response is integrated over triangles with a common vertex.
 */
Eigen::Vector3d distantLoad(const std::vector<Eigen::Vector2d>& vertices, const LoadGreen& green)
{
    Eigen::Vector3d sum = Eigen::Vector3d::Zero();
    const auto      add = [&](const Eigen::Vector2d& p, double area) {
        const double       r = p.norm();
        const LoadResponse f = green.point(std::min(r / green.radius(), std::numbers::pi));
        sum.head<2>() -= area * f.horizontal / r * p;       // away from the load
        sum.z()       += area * f.vertical;
    };
    const Eigen::Vector2d& a = vertices[0];
    for (std::size_t i = 1; i + 1 < vertices.size(); ++i) {
        const Eigen::Vector2d& b = vertices[i];
        const Eigen::Vector2d& c = vertices[i + 1];
        const double           area = 0.5 * cross(b - a, c - a);
        add((a + b + c) / 3.0, CENTRE_W * area);
        for (std::size_t k = 0; k < TRIPLE_X.size(); ++k) {
            const double x = TRIPLE_X[k], y = 1.0 - 2.0 * x;
            add(y * a + x * (b + c), TRIPLE_W[k] * area);
            add(y * b + x * (a + c), TRIPLE_W[k] * area);
            add(y * c + x * (a + b), TRIPLE_W[k] * area);
        }
    }
    return sum;
}

} // namespace

Eigen::Vector3d loadMovement(const std::vector<Eigen::Vector2d>& vertices, double surfaceMass,
                             const LoadGreen& green)
{
    if (vertices.size() < 3) throw DataException("loadMovement: a polygon needs at least 3 vertices.");
    Eigen::Vector3d sum     = Eigen::Vector3d::Zero();
    double          doubled = 0.0, extent = 0.0;
    for (const Eigen::Vector2d& v : vertices) extent = std::max(extent, (v - vertices[0]).norm());
    const bool distant = vertices[0].norm() > DISTANT * extent;
    if (distant) sum = distantLoad(vertices, green);
    for (std::size_t i = 0; i < vertices.size(); ++i) {
        // Differences keep the sign of the area for a distant polygon.
        const Eigen::Vector2d& a = vertices[i];
        const Eigen::Vector2d& b = vertices[(i + 1) % vertices.size()];
        doubled += cross(a - vertices[0], b - vertices[0]);
        if (distant) continue;
        const double length = (b - a).norm();
        if (!(length > 0.0)) continue;
        // The triangle point, a, b in polar coordinates: side at the distance d, position t on it.
        const Eigen::Vector2d u = (b - a) / length;
        const double          d = cross(a, u);
        const double          distance = std::abs(d);
        if (distance <= ON_LINE * std::max(a.norm(), b.norm())) continue;
        const Eigen::Vector2d foot(d * u.y(), -d * u.x());
        const double          s0    = std::asinh(a.dot(u) / distance);
        const double          s1    = std::asinh(b.dot(u) / distance);
        const int             count = std::max(1, static_cast<int>(std::ceil((s1 - s0) / MAX_PANEL)));
        const double          half  = 0.5 * (s1 - s0) / count;
        for (int k = 0; k < count; ++k) {
            const double middle = s0 + (2 * k + 1) * half;
            for (std::size_t j = 0; j < 2 * GAUSS_X.size(); ++j) {
                const std::size_t     m    = j / 2;
                const double          s    = middle + (j % 2 == 0 ? half : -half) * GAUSS_X[m];
                const double          r    = distance * std::cosh(s);
                const double          turn = std::copysign(GAUSS_W[m] * half / std::cosh(s), d);
                const Eigen::Vector2d side = (foot + distance * std::sinh(s) * u) / r;
                const LoadResponse    f    = green.sector(std::min(r / green.radius(), std::numbers::pi));
                sum.head<2>() -= turn * f.horizontal * side;    // away from the load
                sum.z()       += turn * f.vertical;
            }
        }
    }
    return std::copysign(surfaceMass, surfaceMass * doubled) * sum;
}

} // namespace loki::geodesy
