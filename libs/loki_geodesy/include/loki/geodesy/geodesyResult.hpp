#pragma once

#include <loki/geodesy/coordTransform.hpp>
#include <loki/geodesy/geodesicLine.hpp>

#include <string>
#include <vector>

namespace loki::geodesy {

/// @brief Geodesic between two consecutive points.
struct GeodLineResult {
    GeodesicResult geodesic;
    std::string    method;
    std::string    ellipsoidName;
};

/// @brief Result of GeodesyAnalyzer::run().
struct GeodesyResult {
    std::vector<GeodPoint>      points;  ///< Input points in geodetic coordinates.
    std::vector<GeodLineResult> lines;   ///< One line for each pair of consecutive points.
};

} // namespace loki::geodesy
