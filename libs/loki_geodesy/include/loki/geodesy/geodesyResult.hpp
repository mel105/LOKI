#pragma once

#include <loki/geodesy/coordTransform.hpp>
#include <loki/geodesy/geodesicLine.hpp>
#include <loki/geodesy/geodesicPolygon.hpp>

#include <Eigen/Dense>
#include <optional>
#include <string>
#include <vector>

namespace loki::geodesy {

/// @brief Input point.
struct GeodesyPoint {
    GeodPoint       position;
    Eigen::Matrix2d covariance{Eigen::Matrix2d::Zero()};  ///< North, east on the ellipsoid [m^2].
};

/// @brief Second geodetic problem: line between two consecutive points.
struct GeodLineResult {
    GeodesicResult geodesic;
    /// Standard deviations, zero without accuracy columns. NaN if they do not exist
    /// (identical points, a point at a pole).
    double sigmaDistance{ 0.0 };    ///< [m]
    double sigmaAzimuthFwd{ 0.0 };  ///< [deg]
    double sigmaAzimuthRev{ 0.0 };  ///< [deg]
};

/// @brief First geodetic problem: end point of a measured line.
struct DirectPointResult {
    double       azimuthDeg{ 0.0 };     ///< Measured azimuth at the start [deg]
    double       distance{ 0.0 };       ///< Measured distance on the ellipsoid [m]
    double       sigmaAzimuth{ 0.0 };   ///< [deg]
    double       sigmaDistance{ 0.0 };  ///< [m]
    DirectResult end;
    Eigen::Matrix2d covariance{Eigen::Matrix2d::Zero()};  ///< Of the end: north, east [m^2].
    double       ellipseA{ 0.0 };           ///< Semi-major axis at the confidence level [m]
    double       ellipseB{ 0.0 };           ///< Semi-minor axis [m]
    double       ellipseAzimuthDeg{ 0.0 };  ///< Of the major axis, [0, 180)
};

/// @brief Points of the geodesic and of the loxodrome at the same part of their length.
struct LinePoint {
    double share;                    ///< Part of the length, 0 - 1.
    double geodesicLat;              ///< [deg]
    double geodesicLon;              ///< [deg]
    double geodesicAzimuth;          ///< Direction of travel [deg, 0..360)
    double loxodromeLat;             ///< [deg]
    double loxodromeLon;             ///< [deg]
};

/// @brief Two lines between consecutive points.
struct LineComparison {
    GeodesicResult         geodesic;
    double                 loxodromeLength{ 0.0 };   ///< [m]
    double                 loxodromeAzimuth{ 0.0 };  ///< Constant azimuth [deg]
    std::vector<LinePoint> points;
};

/// @brief Polygon on the ellipsoid and on a map.
struct PolygonComparison {
    PolygonResult                polygon;
    double                       sigmaArea{ 0.0 };       ///< [m^2], zero without accuracy.
    double                       sigmaPerimeter{ 0.0 };  ///< [m]
    std::string                  planeName;              ///< Empty without a map.
    std::vector<Eigen::Vector2d> plane;                  ///< Vertices on the map [m].
    double                       planeArea{ 0.0 };       ///< [m^2]
};

/// @brief Result of GeodesyAnalyzer::run().
struct GeodesyResult {
    bool                           hasAccuracy{ false };
    std::vector<GeodesyPoint>      points;  ///< Input points in geodetic coordinates.
    std::vector<GeodLineResult>    lines;   ///< Task "inverse": one for each consecutive pair.
    std::vector<DirectPointResult> ends;    ///< Task "direct": one for each input point.
    std::vector<LineComparison>    comparisons;  ///< Task "line": one for each consecutive pair.
    std::optional<PolygonComparison> polygon;    ///< Task "polygon": points are its vertices.
};

} // namespace loki::geodesy
