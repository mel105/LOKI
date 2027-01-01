#pragma once

#include <loki/geodesy/crustLoad.hpp>
#include <loki/geodesy/deformationConfig.hpp>
#include <loki/geodesy/earthModel.hpp>

#include <Eigen/Dense>

#include <string>
#include <vector>

namespace loki::geodesy {

/// @brief Loads and points in the coordinates of the files; geodetic = longitude, latitude [deg].
struct CrustLoadData {
    std::vector<LoadPolygon>     loads;
    std::vector<std::string>     ids;           ///< Points where the movement is wanted.
    std::vector<Eigen::Vector2d> points;
    EarthModel                   earth{ preliminaryEarth() };
    bool                         geodetic{false};
    std::string                  dataset;       ///< Name for the output files.
};

/**
 * @brief Reads the loads, the points and the upper layers of the Earth.
 *
 * Loads, one vertex in a line, the vertices in order around the area:
 *   name; two coordinates; height of the load [m]; density [kg/m^3]
 * Height and density can be only in the first line of an area; without a density the one
 * from the configuration is used. A negative height is a removed load, also a hole.
 * Points: name; two coordinates. Geodetic coordinates are latitude; longitude [deg].
 *
 * @throws FileNotFoundException, ParseException with the number of the line, DataException.
 */
[[nodiscard]] CrustLoadData loadCrustLoads(const DeformationAppConfig& cfg);

} // namespace loki::geodesy
