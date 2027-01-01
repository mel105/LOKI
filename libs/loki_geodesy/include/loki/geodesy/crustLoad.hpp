#pragma once

#include <loki/geodesy/loadGreen.hpp>

#include <Eigen/Dense>

#include <string>
#include <vector>

namespace loki::geodesy {

/// @brief Area under a uniform load; the last vertex is joined to the first.
struct LoadPolygon {
    std::string                  name;
    std::vector<Eigen::Vector2d> vertices;          ///< East, north, or longitude, latitude [deg].
    double                       surfaceMass{0.0};  ///< [kg/m^2], negative = the mass was removed.
};

/**
 * @brief Movement of a point by a uniform load on a polygon, east, north, up [m].
 *
 * The integral over the polygon is turned into integrals along its sides, so there is no
 * grid and the result is exact also inside the load and next to its edge.
 *
 * @param vertices    Vertices relative to the point: east, north [m], in any direction
 *                    around the polygon. Distances from the point must be true.
 * @param surfaceMass Mass of the load on a square metre [kg/m^2].
 */
[[nodiscard]] Eigen::Vector3d loadMovement(const std::vector<Eigen::Vector2d>& vertices,
                                           double surfaceMass, const LoadGreen& green);

} // namespace loki::geodesy
