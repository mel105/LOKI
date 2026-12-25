#pragma once

#include <loki/geodesy/geodesyResult.hpp>
#include <loki/geodesy/geodesyAnalyzer.hpp>

#include <string>
#include <vector>

namespace loki::geodesy {

/**
 * @brief Gnuplot-based plotter for geodesy results.
 *
 * Produces the bar chart of geodesic distances (distance task). The accuracy
 * plots of loki_accuracy are drawn by LOKI Studio from its CSV files.
 *
 * Output name: geodesy_<dataset>_<tag>_<suffix>.png
 */
class PlotGeodesy {
public:

    /**
     * @brief Construct with config and dataset identifier.
     * @param cfg       GeodesyConfig (provides imgDir, ellipsoid name).
     * @param datasetId Stem of the input filename, used in output file names.
     */
    explicit PlotGeodesy(const GeodesyConfig& cfg,
                         const std::string&    datasetId);

    /**
     * @brief Plot bar chart of geodesic distances between consecutive points.
     * @param lines  Vector of GeodLineResult (one per point pair).
     */
    void plotDistances(const std::vector<GeodLineResult>& lines) const;

private:

    GeodesyConfig m_cfg;
    std::string   m_datasetId;
    std::string   m_outDir;

    /// Build output file path: m_outDir/geodesy_<datasetId>_<tag>_<suffix>.png
    std::string outPath(const std::string& tag, const std::string& suffix) const;
};

} // namespace loki::geodesy
