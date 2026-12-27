#pragma once

#include <loki/geodesy/geodesyConfig.hpp>
#include <loki/geodesy/geodesyResult.hpp>

#include <string>
#include <vector>

namespace loki::geodesy {

/**
 * @brief Gnuplot-based plotter for geodesy results.
 *
 * Produces the bar chart of geodesic distances (task "inverse"). The other plots
 * are drawn by LOKI Studio from the CSV files.
 *
 * Output name: geodesy_<dataset>_<tag>_<suffix>.png
 */
class PlotGeodesy {
public:

    /**
     * @brief Construct with config and dataset identifier.
     * @param cfg       Program configuration, the images go to its imgDir.
     * @param datasetId Stem of the input filename, used in output file names.
     */
    explicit PlotGeodesy(const loki::GeodesyAppConfig& cfg,
                         const std::string&    datasetId);

    /**
     * @brief Plot bar chart of geodesic distances between consecutive points.
     * @param lines  Vector of GeodLineResult (one per point pair).
     */
    void plotDistances(const std::vector<GeodLineResult>& lines) const;

private:

    std::string   m_datasetId;
    std::string   m_outDir;

    /// Build output file path: m_outDir/geodesy_<datasetId>_<tag>_<suffix>.png
    std::string outPath(const std::string& tag, const std::string& suffix) const;
};

} // namespace loki::geodesy
