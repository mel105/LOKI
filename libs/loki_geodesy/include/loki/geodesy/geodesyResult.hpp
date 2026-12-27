#pragma once

#include <loki/geodesy/coordTransform.hpp>
#include <loki/geodesy/geodesicLine.hpp>

#include <Eigen/Dense>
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

/// @brief Result of GeodesyAnalyzer::run().
struct GeodesyResult {
    bool                           hasAccuracy{ false };
    std::vector<GeodesyPoint>      points;  ///< Input points in geodetic coordinates.
    std::vector<GeodLineResult>    lines;   ///< Task "inverse": one for each consecutive pair.
    std::vector<DirectPointResult> ends;    ///< Task "direct": one for each input point.
};

} // namespace loki::geodesy
