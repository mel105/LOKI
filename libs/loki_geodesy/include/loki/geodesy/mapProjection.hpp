#pragma once

#include <loki/geodesy/coordTransform.hpp>
#include <loki/math/ellipsoid.hpp>

#include <Eigen/Dense>
#include <array>
#include <string>

namespace loki::geodesy {

/// @brief Projection method.
enum class ProjectionType {
    TRANSVERSE_MERCATOR,   ///< Conformal, small distortion along a meridian (UTM).
    LAMBERT_AZIMUTHAL,     ///< Lambert azimuthal equal-area (LAEA).
    LAMBERT_CONIC,         ///< Lambert conformal conic with two standard parallels (LCC).
    KROVAK                 ///< Oblique conformal conic of S-JTSK; its constants are fixed.
};

/// @brief Parameters of a projection. Angles in degrees, lengths in metres.
struct ProjectionParameters {
    ProjectionType type{ProjectionType::TRANSVERSE_MERCATOR};
    std::string    name;                 ///< Shown to the user, e.g. "UTM 33N".
    double         lat0{0.0};            ///< Latitude of the origin.
    double         lon0{0.0};            ///< Central meridian.
    double         lat1{0.0};            ///< First standard parallel (LAMBERT_CONIC).
    double         lat2{0.0};            ///< Second standard parallel (LAMBERT_CONIC).
    double         k0{1.0};              ///< Scale of the central meridian (TRANSVERSE_MERCATOR).
    double         falseEasting{0.0};
    double         falseNorthing{0.0};
};

/// @brief Position on the map [m].
struct MapPoint { double easting, northing; };

/**
 * @brief Distortion of a projection at one point (Tissot indicatrix).
 *
 * A scale is the length on the map divided by the length on the ellipsoid.
 */
struct ProjectionDistortion {
    double scaleMax      {1.0};  ///< Largest scale over all directions.
    double scaleMin      {1.0};  ///< Smallest scale over all directions.
    double areaScale     {1.0};  ///< Area on the map / area on the ellipsoid.
    double angularDeg    {0.0};  ///< Largest change of an angle between two directions [deg].
    double convergenceDeg{0.0};  ///< Bearing of the grid north, clockwise from true north [deg].
};

/// @brief UTM zone 1 - 60 of a point, with the exceptions for Norway and Svalbard.
[[nodiscard]] int utmZone(double latDeg, double lonDeg);

/**
 * @brief Parameters of a UTM zone.
 * @param zone  Zone number 1 - 60.
 * @param south True for the southern hemisphere (false northing 10 000 km).
 * @throws ConfigException if the zone does not exist.
 */
[[nodiscard]] ProjectionParameters utmParameters(int zone, bool south);

/**
 * @brief Krovak projection as easting and northing, EPSG:5514 (both negative).
 *
 * Belongs to the Bessel ellipsoid; the usual Y and X are -easting and -northing.
 */
[[nodiscard]] ProjectionParameters krovakParameters();

/**
 * @brief Map projection of the ellipsoid with its Jacobian and distortion.
 *
 * Transverse Mercator uses the Krueger series to the sixth order of the third
 * flattening (Karney 2011, J. Geod. 85), the others the closed ellipsoidal
 * formulas (Snyder 1987, USGS Prof. Paper 1395). Krovak follows the same source.
 */
class MapProjection {
public:

    /**
     * @brief Prepares the constants of the projection.
     * @throws ConfigException for parameters that define no projection.
     */
    MapProjection(ProjectionParameters parameters, const loki::math::Ellipsoid& ellipsoid);

    /**
     * @brief Geodetic coordinates [deg] to the map.
     * @throws DataException outside the area where the projection is usable.
     */
    [[nodiscard]] MapPoint forward(double latDeg, double lonDeg) const;

    /**
     * @brief Map to geodetic coordinates [deg]; the height of the result is zero.
     * @throws DataException if the point is not on the map.
     */
    [[nodiscard]] GeodPoint inverse(double easting, double northing) const;

    /// @brief d(easting, northing) / d(latitude, longitude) [m/rad], latitude in the first column.
    [[nodiscard]] Eigen::Matrix2d jacobian(double latDeg, double lonDeg) const;

    /// @brief Distortion at a point.
    [[nodiscard]] ProjectionDistortion distortion(double latDeg, double lonDeg) const;

    /// @brief Parameters given to the constructor.
    [[nodiscard]] const ProjectionParameters& parameters() const noexcept { return m_par; }

private:
    /// Map position without the false origin and its derivatives.
    struct Projected {
        double          x{0.0};
        double          y{0.0};
        Eigen::Matrix2d jacobian;
    };

    static constexpr int SERIES_ORDER = 6;

    ProjectionParameters  m_par;
    loki::math::Ellipsoid m_ell;

    // Transverse Mercator
    std::array<double, SERIES_ORDER> m_alpha{};      ///< Coefficients of the Krueger series.
    double                           m_radius{0.0};  ///< Scaled rectifying radius; LAEA: authalic.
    double                           m_xi0{0.0};     ///< Northing of the origin / m_radius.
    // Lambert conic
    double m_n{0.0};      ///< Cone constant.
    double m_aF{0.0};
    double m_rho0{0.0};
    // Lambert azimuthal
    double m_qPole{0.0};
    double m_sinBeta0{0.0};
    double m_cosBeta0{1.0};
    double m_d{1.0};
    // Krovak: conformal sphere and cone; m_n is the cone constant
    double m_sphereB{1.0};      ///< Exponent of the conformal sphere.
    double m_sphereShift{0.0};  ///< Added to its isometric latitude.
    double m_coneIso{0.0};      ///< Isometric latitude of the cartographic parallel.

    [[nodiscard]] double    _longitudeDifference(double lonDeg) const;
    [[nodiscard]] double    _isometricLatitude(double lat) const;
    [[nodiscard]] double    _latitudeFromIsometric(double psi) const;
    [[nodiscard]] double    _authalicQ(double lat) const;
    [[nodiscard]] double    _latitudeFromAuthalicQ(double q) const;
    [[nodiscard]] double    _conicScaleBase(double lat) const;
    [[nodiscard]] Projected _project(double latDeg, double lonDeg) const;
    [[nodiscard]] Projected _transverseMercator(double lat, double dLon) const;
    [[nodiscard]] Projected _lambertConic(double lat, double dLon) const;
    [[nodiscard]] Projected _lambertAzimuthal(double lat, double dLon) const;
    [[nodiscard]] Projected _krovak(double lat, double dLon) const;
};

} // namespace loki::geodesy
