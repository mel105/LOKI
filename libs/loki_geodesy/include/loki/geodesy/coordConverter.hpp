#pragma once

#include <loki/geodesy/coordTransform.hpp>
#include <loki/geodesy/mapProjection.hpp>
#include <loki/geodesy/referenceFrame.hpp>
#include <loki/geodesy/sjtsk.hpp>
#include <loki/math/ellipsoid.hpp>

#include <Eigen/Dense>
#include <optional>
#include <string>

namespace loki::geodesy {

/// @brief Upper-case name of a coordinate system: "ECEF", "GEOD", "SPHERE", "ENU",
/// "UTM", "LAEA", "LCC", "JTSK".
std::string systemName(InputCoordSystem system);

/// @brief What a system needs besides its name.
struct SystemDefinition {
    std::optional<MapProjection> projection;  ///< Needed for UTM, LAEA and LCC.
    std::optional<SjtskSystem>   jtsk;        ///< Needed for JTSK.
    std::optional<HeightSystem>  heights;     ///< National heights; nothing = ellipsoidal ones.
                                              ///< Only for GEOD and the maps.
};

/// @brief Position (or position and velocity) with its covariance.
struct StateWithCovariance {
    Eigen::VectorXd position;
    Eigen::MatrixXd covariance;
};

/**
 * @brief Converts points and their covariances between two coordinate systems.
 *
 * One place that picks the right tr...() function of coordTransform.hpp, shared
 * by the programs of the geodesy group. Projected coordinates go through GEOD on
 * the same ellipsoid; their third coordinate is the ellipsoidal height or, if set,
 * a national one. S-JTSK and national heights are defined in ETRS89 (ETRF2000):
 * the coordinates on the other side must be in it, or a change of the frame must
 * lead to it.
 * A change of the reference frame is made in ECEF between the two systems.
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
     * @param inputDefinition  Projection and heights of the input points.
     * @param outputDefinition Projection and heights of the results.
     * @param frame            Change of the reference frame and epoch; nothing = the same frame.
     *                         The ENU origin is in the frame of the ENU coordinates.
     * @throws ConfigException if a needed definition is missing or the heights do not
     *                         belong to the system.
     */
    CoordConverter(InputCoordSystem input, InputCoordSystem output,
                   const loki::math::Ellipsoid& ellipsoid,
                   const GeodPoint& origin, RefBody refBody = RefBody::ELLIPSOID,
                   SystemDefinition inputDefinition = {},
                   SystemDefinition outputDefinition = {},
                   std::optional<FrameTransform> frame = std::nullopt);

    /**
     * @brief Converts one point; the covariance is propagated with the Jacobian.
     *
     * With equal systems and no change of the frame the input is returned unchanged.
     *
     * @param position   State vector of size 3 or 6; angles in degrees.
     * @param covariance Covariance in the units of the position.
     */
    [[nodiscard]] StateWithCovariance convert(const Eigen::VectorXd& position,
                                              const Eigen::MatrixXd& covariance) const;

    /**
     * @brief Displacement of a point caused by the change of the frame and epoch.
     * @param position Input position; the change must be set in the constructor.
     * @return East, north, up [m]; zero without a change of the frame.
     */
    [[nodiscard]] Eigen::Vector3d frameShift(const Eigen::VectorXd& position) const;

    /// @brief Change of the reference frame, if there is one.
    [[nodiscard]] const std::optional<FrameTransform>& frame() const noexcept { return m_frame; }

    /// @brief System of the input points.
    [[nodiscard]] InputCoordSystem input() const noexcept { return m_input; }

    /// @brief System of the results.
    [[nodiscard]] InputCoordSystem output() const noexcept { return m_output; }

    /// @brief Projection and heights of the input points.
    [[nodiscard]] const SystemDefinition& inputDefinition() const noexcept
    { return m_inputDefinition; }

    /// @brief Projection and heights of the results.
    [[nodiscard]] const SystemDefinition& outputDefinition() const noexcept
    { return m_outputDefinition; }

    /**
     * @brief Geodetic coordinates with the ellipsoidal height of a converted point.
     * @param position Result of convert(); the output system must be GEOD or a map.
     */
    [[nodiscard]] GeodPoint geodeticOfOutput(const Eigen::VectorXd& position) const;

private:
    InputCoordSystem      m_input;
    InputCoordSystem      m_output;
    loki::math::Ellipsoid m_ell;
    GeodPoint             m_origin;
    RefBody               m_refBody;
    SystemDefinition      m_inputDefinition;
    SystemDefinition      m_outputDefinition;
    std::optional<FrameTransform> m_frame;

    /// Input point in one of the systems ECEF, GEOD, SPHERE, ENU, in the input frame.
    [[nodiscard]] StateWithCovariance _inputTo(InputCoordSystem to,
                                               StateWithCovariance state) const;
    /// Point in ECEF, GEOD, SPHERE or ENU to the output system.
    [[nodiscard]] StateWithCovariance _toOutput(InputCoordSystem from,
                                                StateWithCovariance state) const;

    /// Conversion between ECEF, GEOD, SPHERE and ENU.
    [[nodiscard]] StateWithCovariance _convertSpatial(InputCoordSystem from, InputCoordSystem to,
                                                      const StateWithCovariance& state) const;
};

/**
 * @brief Length in metres of one unit of each coordinate at a point.
 *
 * One degree of latitude and longitude for GEOD and SPHERE, 1 for coordinates
 * in metres (metres on the map for a projection). Turns a covariance in degrees into metres: S_m = D * S * D.
 *
 * @param system   System of the position.
 * @param position Position, first three elements are used.
 * @param ell      Ellipsoid of geodetic coordinates.
 */
[[nodiscard]] Eigen::Vector3d metresPerUnit(InputCoordSystem system,
                                            const Eigen::VectorXd& position,
                                            const loki::math::Ellipsoid& ell);

/// @brief Metres in one "m", "cm" or "mm". @throws ConfigException for another unit.
[[nodiscard]] double metresPerLengthUnit(const std::string& lengthUnit);

/**
 * @brief Covariance of an input file in the units of the position (metres, degrees).
 *
 * @param covariance Covariance of size 3 or 6 in the units of the file.
 * @param system     System of the position.
 * @param position   Position the covariance belongs to.
 * @param lengthUnit "m" | "cm" | "mm"
 * @param angleUnit  "deg" | "arcsec" | "length" (angles as lengths in lengthUnit);
 *                   used only with GEOD and SPHERE.
 * @param ell        Ellipsoid of geodetic coordinates.
 * @throws DataException for the angle unit "length" at a pole.
 */
[[nodiscard]] Eigen::MatrixXd covarianceInPositionUnits(const Eigen::MatrixXd& covariance,
                                                        InputCoordSystem system,
                                                        const Eigen::VectorXd& position,
                                                        const std::string& lengthUnit,
                                                        const std::string& angleUnit,
                                                        const loki::math::Ellipsoid& ell);

} // namespace loki::geodesy
