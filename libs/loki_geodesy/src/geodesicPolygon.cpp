#include <loki/geodesy/geodesicPolygon.hpp>

#include <loki/core/exceptions.hpp>

#include <geodesic.h>

#include <cmath>
#include <numbers>

using namespace loki;
using namespace loki::math;

namespace loki::geodesy {

namespace {

constexpr double      DEG2RAD      = std::numbers::pi / 180.0;
constexpr double      FULL_CIRCLE  = 360.0;
constexpr std::size_t MIN_VERTICES = 3;

/// Twice the signed area of a triangle; the sign tells the side of c from a to b.
double orientation(const Eigen::Vector2d& a, const Eigen::Vector2d& b, const Eigen::Vector2d& c)
{
    return (b.x() - a.x()) * (c.y() - a.y()) - (b.y() - a.y()) * (c.x() - a.x());
}

} // namespace

PolygonResult geodesicPolygon(const std::vector<GeodPoint>& vertices, const Ellipsoid& ell)
{
    if (vertices.size() < MIN_VERTICES) {
        throw DataException("A polygon needs at least three vertices, got "
                            + std::to_string(vertices.size()) + ".");
    }
    geod_geodesic g{};
    geod_init(&g, ell.a, ell.f);
    geod_polygon polygon{};
    geod_polygon_init(&polygon, 0);

    PolygonResult r;
    r.sides.reserve(vertices.size());
    for (std::size_t i = 0; i < vertices.size(); ++i) {
        const GeodPoint& a = vertices[i];
        const GeodPoint& b = vertices[(i + 1) % vertices.size()];
        r.sides.push_back(geodesicInverse(a.lat, a.lon, b.lat, b.lon, ell));
        geod_polygon_addpoint(&g, &polygon, a.lat, a.lon);
    }
    double area{};
    geod_polygon_compute(&g, &polygon, 0, 1, &area, &r.perimeter);     // positive = left turns
    r.area      = std::abs(area);
    r.clockwise = area < 0.0;
    return r;
}

Eigen::Matrix<double, Eigen::Dynamic, 4>
polygonJacobian(const PolygonResult& polygon, const std::vector<GeodPoint>& vertices,
                const Ellipsoid& ell)
{
    const std::size_t n = vertices.size();
    if (polygon.sides.size() != n) {
        throw DataException("polygonJacobian: the polygon has other vertices.");
    }
    // Area between two positions of a side for 1 m at one of its ends.
    const auto swept = [&](std::size_t side) {
        const double middle =
            (vertices[side].lat + vertices[(side + 1) % n].lat) / 2.0 * DEG2RAD;
        const double radius = ell.R(middle);
        return radius * std::tan(polygon.sides[side].distance / (2.0 * radius));
    };
    // Unit vector (north, east) along a side in the direction of the walk.
    const auto direction = [](double azimuthDeg) {
        return Eigen::Vector2d(std::cos(azimuthDeg * DEG2RAD), std::sin(azimuthDeg * DEG2RAD));
    };
    const auto right = [](const Eigen::Vector2d& d) { return Eigen::Vector2d(-d.y(), d.x()); };

    // The inside is on the left of a side for vertices against the clock.
    const double sign = polygon.clockwise ? -1.0 : 1.0;
    Eigen::Matrix<double, Eigen::Dynamic, 4> j(static_cast<Eigen::Index>(n), 4);
    for (std::size_t i = 0; i < n; ++i) {
        const std::size_t     before = (i + n - 1) % n;
        const Eigen::Vector2d in     = direction(polygon.sides[before].azimuthRev - 180.0);
        const Eigen::Vector2d out    = direction(polygon.sides[i].azimuthFwd);
        const Eigen::Vector2d area   = sign * (swept(before) * right(in) + swept(i) * right(out));
        const Eigen::Vector2d length = in - out;
        j.row(static_cast<Eigen::Index>(i)) << area.x(), area.y(), length.x(), length.y();
    }
    return j;
}

double planeArea(const std::vector<Eigen::Vector2d>& vertices)
{
    if (vertices.empty()) return 0.0;
    double twice = 0.0;       // from the first vertex, map coordinates have too many digits
    for (std::size_t i = 1; i + 1 < vertices.size(); ++i) {
        twice += orientation(vertices.front(), vertices[i], vertices[i + 1]);
    }
    return std::abs(twice) / 2.0;
}

std::vector<SidePair> crossedSides(const std::vector<GeodPoint>& vertices)
{
    const std::size_t n = vertices.size();
    std::vector<Eigen::Vector2d> p;
    p.reserve(n);
    for (const GeodPoint& v : vertices) {
        // Longitudes continue across the date line.
        const double lon = p.empty() ? v.lon
                         : p.back().x() + std::remainder(v.lon - p.back().x(), FULL_CIRCLE);
        p.emplace_back(lon, v.lat);
    }
    std::vector<SidePair> crossed;
    for (std::size_t i = 0; i < n; ++i) {
        for (std::size_t k = i + 2; k < n; ++k) {
            if (i == 0 && k == n - 1) continue;                 // neighbours
            const Eigen::Vector2d &a = p[i], &b = p[i + 1], &c = p[k], &d = p[(k + 1) % n];
            if (orientation(a, b, c) * orientation(a, b, d) < 0.0
                && orientation(c, d, a) * orientation(c, d, b) < 0.0) {
                crossed.push_back({i, k});
            }
        }
    }
    return crossed;
}

} // namespace loki::geodesy
