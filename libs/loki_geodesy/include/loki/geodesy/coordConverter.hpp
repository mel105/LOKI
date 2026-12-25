#pragma once

#include <loki/geodesy/coordTransform.hpp>
#include <loki/math/ellipsoid.hpp>

#include <Eigen/Dense>
#include <string>

namespace loki::geodesy {

/// @brief Upper-case name of a coordinate system: "ECEF", "GEOD", "SPHERE", "ENU".
std::string systemName(InputCoordSystem system);

/// @brief Position (or position and velocity) with its covariance.
struct StateWithCovariance {
    Eigen::VectorXd position;
    Eigen::MatrixXd covariance;
};

/**
 * @brief Converts points and their covariances between two coordinate systems.
 *
 * One place that picks the right tr...() function of coordTransform.hpp, shared
 * by the programs of the geodesy group.
 */
class CoordConverter {
public:

    /**
     * @brief Sets the two systems and the reference body.
     * @param input     System of the points passed to convert().
     * @param output    System of the results.
     * @param ellipsoid Ellipsoid of geodetic coordinates.
     * @param origin    ENU origin, used only when one of the systems is ENU.
     * @param refBody   Meaning of the origin, see RefBody.
     */
    CoordConverter(InputCoordSystem input, InputCoordSystem output,
                   const loki::math::Ellipsoid& ellipsoid,
                   const GeodPoint& origin, RefBody refBody = RefBody::ELLIPSOID);

    /**
     * @brief Converts one point; the covariance is propagated with the Jacobian.
     *
     * With equal systems the input is returned unchanged.
     *
     * @param position   State vector of size 3 or 6; angles in degrees.
     * @param covariance Covariance in the units of the position.
     */
    [[nodiscard]] StateWithCovariance convert(const Eigen::VectorXd& position,
                                              const Eigen::MatrixXd& covariance) const;

    /// @brief System of the input points.
    [[nodiscard]] InputCoordSystem input() const noexcept { return m_input; }

    /// @brief System of the results.
    [[nodiscard]] InputCoordSystem output() const noexcept { return m_output; }

private:
    InputCoordSystem      m_input;
    InputCoordSystem      m_output;
    loki::math::Ellipsoid m_ell;
    GeodPoint             m_origin;
    RefBody               m_refBody;
};

/**
 * @brief Length in metres of one unit of each coordinate at a point.
 *
 * One degree of latitude and longitude for GEOD and SPHERE, 1 for coordinates
 * in metres. Turns a covariance in degrees into metres: S_m = D * S * D.
 *
 * @param system   System of the position.
 * @param position Position, first three elements are used.
 * @param ell      Ellipsoid of geodetic coordinates.
 */
[[nodiscard]] Eigen::Vector3d metresPerUnit(InputCoordSystem system,
                                            const Eigen::VectorXd& position,
                                            const loki::math::Ellipsoid& ell);

} // namespace loki::geodesy
