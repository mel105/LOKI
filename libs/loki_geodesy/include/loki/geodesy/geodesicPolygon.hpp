#pragma once

#include <loki/geodesy/coordTransform.hpp>
#include <loki/geodesy/geodesicLine.hpp>
#include <loki/math/ellipsoid.hpp>

#include <Eigen/Dense>
#include <vector>

namespace loki::geodesy {

/// @brief Polygon with geodesic sides on the ellipsoid.
struct PolygonResult {
    double area{0.0};               ///< Of the smaller part of the Earth, positive [m^2].
    double perimeter{0.0};          ///< [m]
    bool   clockwise{false};        ///< Order of the vertices seen from above.
    std::vector<GeodesicResult> sides;  ///< From each vertex to the next one.
};

/**
 * @brief Area and perimeter of a closed polygon; the last vertex is joined to the first.
 *
 * The area is computed on the ellipsoid (Karney 2013), not on a map. The sides must
 * not cross each other, see crossedSides().
 *
 * @param vertices At least three points in one direction around the polygon; heights
 *                 are not used.
 * @param ell      Reference ellipsoid, or meanSphere().
 * @throws DataException for fewer than three vertices or invalid coordinates.
 */
[[nodiscard]] PolygonResult geodesicPolygon(const std::vector<GeodPoint>& vertices,
                                            const loki::math::Ellipsoid& ell);

/**
 * @brief Derivatives of the area and the perimeter by a move of each vertex.
 *
 * Row i: (area by north, area by east [m], perimeter by north, perimeter by east) of
 * the vertex i. The area next to a side is computed on a sphere with the local
 * radius; the error of the derivatives is below 1 % also for sides of 1000 km.
 */
[[nodiscard]] Eigen::Matrix<double, Eigen::Dynamic, 4>
polygonJacobian(const PolygonResult& polygon, const std::vector<GeodPoint>& vertices,
                const loki::math::Ellipsoid& ell);

/// @brief Area of a polygon in a plane, positive [m^2]. The sides are straight on the map.
[[nodiscard]] double planeArea(const std::vector<Eigen::Vector2d>& vertices);

/// @brief Two sides, counted from zero.
struct SidePair { std::size_t first, second; };

/**
 * @brief Finds sides that cross each other, i.e. vertices in a wrong order.
 *
 * Works with longitudes and latitudes as in a plane, so it is meant for polygons
 * that do not contain a pole.
 *
 * @return The crossing pairs, empty for a correct polygon.
 */
[[nodiscard]] std::vector<SidePair> crossedSides(const std::vector<GeodPoint>& vertices);

} // namespace loki::geodesy
