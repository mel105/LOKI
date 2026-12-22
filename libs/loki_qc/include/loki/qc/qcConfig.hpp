#pragma once

#include "loki/core/config.hpp"

#include <string>
#include <vector>

namespace loki {

// -----------------------------------------------------------------------------
//  QcConfig  (sub-configs defined outside to avoid GCC 13 aggregate-init bug)
// -----------------------------------------------------------------------------

/**
 * @brief Per-method outlier detection settings for the QC pipeline.
 */
struct QcOutlierConfig {
    bool   iqrEnabled      {true};
    double iqrMultiplier   {1.5};
    bool   madEnabled      {true};
    double madMultiplier   {3.0};
    bool   zscoreEnabled   {true};
    double zscoreThreshold {3.0};
};

/**
 * @brief Seasonal feasibility settings for the QC pipeline.
 *
 * Controls whether MEDIAN_YEAR gap filling is recommended and whether
 * the seasonal consistency section runs. Auto-disabled for sub-hourly data.
 */
struct QcSeasonalConfig {
    bool   enabled           {true};  ///< Auto-disabled when median step > 3600 s.
    int    minYearsPerSlot   {5};     ///< Min valid years per MedianYearSeries slot.
    double minMonthCoverage  {0.5};   ///< Min fraction of months with data per year.
};

// QcOutlierConfig and QcSeasonalConfig defined above (GCC 13 pattern).

/**
 * @brief Top-level configuration for the loki_qc pipeline.
 */
struct QcConfig {
    bool             temporalEnabled     {true};   ///< Section 1: coverage analysis.
    bool             statsEnabled        {true};   ///< Section 2: descriptive statistics.
    bool             outlierEnabled      {true};   ///< Section 3: outlier detection.
    bool             samplingEnabled     {true};   ///< Section 4: sampling rate analysis.
    bool             seasonalEnabled     {true};   ///< Section 5: seasonal consistency (auto-disabled).
    bool             hurstEnabled        {true};   ///< Include Hurst exponent (slow for large n).
    int              maWindowSize        {365};    ///< MA window for deseasonalization before outlier detection.
    QcOutlierConfig  outlier             {};
    QcSeasonalConfig seasonal            {};
    double           significanceLevel   {0.05};
    double           uniformityThreshold {0.05};  ///< Fraction of non-uniform steps -> Lomb-Scargle recommended.
    double           minSpanYears        {10.0};  ///< Min span for MEDIAN_YEAR gap fill recommendation.
};

// -----------------------------------------------------------------------------
//  QcPlotConfig
// -----------------------------------------------------------------------------

/**
 * @brief Plot flags of the qc pipeline (JSON section "plots").
 */
struct QcPlotConfig {
    bool qcCoverage  {true};   ///< Time-axis coverage plot (valid/gap/outlier colour bands).
    bool qcHistogram {true};   ///< Value histogram with normal fit overlay.
    bool qcAcf       {false};  ///< ACF of valid observations.
};

// -----------------------------------------------------------------------------
//  QcAppConfig
// -----------------------------------------------------------------------------

/**
 * @brief Complete configuration of the qc program.
 *
 * Shared sections (workspace, input, output, plots, stats) come from the
 * base struct; QcConfigLoader fills the qc sections.
 */
struct QcAppConfig : AppConfig {
    QcConfig     qc;
    QcPlotConfig qcPlots;
};

} // namespace loki
