#pragma once

#include <loki/outlier/outlierCleaner.hpp>
#include <loki/outlier/outlierConfig.hpp>
#include <loki/outlier/outlierDetector.hpp>
#include <loki/outlier/plotOutlier.hpp>
#include <loki/timeseries/timeSeries.hpp>

#include <memory>

namespace loki::outlier {

/**
 * @brief Runs the loki_outlier pipeline for one time series.
 *
 * Pipeline:
 *   1. Deseasonalization (outlier.deseasonalization).
 *   2. Detection: IQR / MAD / Z-score via OutlierCleaner, or the hat matrix
 *      (DEH) method when outlier.detection.method = "hat_matrix" and
 *      outlier.hat_matrix.enabled = true.
 *   3. Replacement of the detected positions (outlier.replacement).
 *   4. CSV to OUTPUT/CSV/ (<series>_outlier.csv or <series>_hat_matrix.csv),
 *      hat matrix protocol to OUTPUT/PROTOCOLS/, plots via PlotOutlier.
 *
 * CSV, protocol and plot failures are logged and do not stop the series.
 */
class OutlierAnalyzer {
public:

    /**
     * @brief Builds the detector and cleaner from the configuration.
     * @param cfg Full OutlierAppConfig; must outlive the analyzer.
     */
    explicit OutlierAnalyzer(const OutlierAppConfig& cfg);

    OutlierAnalyzer(const OutlierAnalyzer&)            = delete;
    OutlierAnalyzer& operator=(const OutlierAnalyzer&) = delete;

    /**
     * @brief Runs the pipeline on one series.
     * @param ts Input time series.
     * @throws LOKIException from deseasonalization or detection.
     */
    void run(const TimeSeries& ts) const;

private:

    const OutlierAppConfig&          m_cfg;
    bool                             m_useHatMatrix;
    std::unique_ptr<OutlierDetector> m_detector;
    std::unique_ptr<OutlierCleaner>  m_cleaner;   ///< Holds a reference to *m_detector.
    PlotOutlier                      m_plotter;
};

} // namespace loki::outlier
