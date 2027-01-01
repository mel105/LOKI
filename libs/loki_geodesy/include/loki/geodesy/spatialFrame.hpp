#pragma once

#include <loki/geodesy/coordConverter.hpp>
#include <loki/geodesy/networkConfig.hpp>

#include <Eigen/Dense>

#include <array>
#include <functional>
#include <string>
#include <vector>

namespace loki::geodesy {

/**
 * @brief System of the coordinates in the files of a network in space.
 *
 * Local coordinates (E, N, height) have no place on the Earth, but the lines of sight need its
 * curvature. They are put on the ellipsoid at the latitude of 45 degrees with the middle of the
 * given points in the origin of a transverse Mercator projection with the scale of 1. Their mean
 * height is on the ellipsoid, so a distance in the plan is a distance at the mean height. Lengths
 * change by 0.3 mm in a network of 5 km, by 0.002 mm in one of 1 km.
 */
class SpatialFrame {
public:

    /**
     * @brief Takes the system from network.spatial.
     * @param given Coordinates of all points in the file, used for the origin of "local".
     * @throws DataException without points in the "local" system.
     */
    SpatialFrame(const NetworkConfig& cfg, const std::vector<Eigen::Vector3d>& given);

    /// @brief Coordinates of the file [m, deg] to ECEF.
    [[nodiscard]] Eigen::Vector3d toEcef(const Eigen::Vector3d& coordinates) const;

    /// @brief ECEF to the coordinates of the file.
    [[nodiscard]] Eigen::Vector3d fromEcef(const Eigen::Vector3d& ecef) const;

    /// @brief Rotation from ECEF to the axes in which vectors are measured.
    [[nodiscard]] const Eigen::Matrix3d& vectorAxes() const noexcept { return m_vectorAxes; }

    /// @brief Names of the components of a vector, e.g. "X", "Y", "Z".
    [[nodiscard]] std::array<std::string, 3> vectorNames() const;

    /// @brief Names of the coordinates.
    [[nodiscard]] std::array<std::string, 3> names() const;

    /// @brief True if the first two coordinates are latitude and longitude in degrees.
    [[nodiscard]] bool isAngular() const noexcept { return m_system == InputCoordSystem::GEOD; }

    /// @brief System and heights for the protocol.
    [[nodiscard]] std::string description() const;

    /// @brief Height of the quasigeoid at a latitude and longitude [deg]; empty for ellipsoidal heights.
    [[nodiscard]] std::function<double(double, double)> geoidHeight() const;

private:
    bool             m_isLocal;
    bool             m_south;           ///< Axes to the west and south.
    InputCoordSystem m_system;          ///< UTM for local coordinates.
    SystemDefinition m_definition;
    CoordConverter   m_toEcef;
    CoordConverter   m_fromEcef;
    double           m_meanHeight{0.0}; ///< Only for local coordinates.
    Eigen::Matrix3d  m_vectorAxes{Eigen::Matrix3d::Identity()};
};

} // namespace loki::geodesy
