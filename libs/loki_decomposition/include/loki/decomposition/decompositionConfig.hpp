#pragma once

#include "loki/core/config.hpp"

#include <string>
#include <vector>

namespace loki {

// -----------------------------------------------------------------------------
//  DecompositionConfig  (sub-configs defined outside to avoid GCC 13 aggregate-init bug)
// -----------------------------------------------------------------------------

/// Decomposition method selection.
enum class DecompositionMethodEnum {
    CLASSICAL, ///< Moving-average trend + per-slot seasonal median/mean.
    STL        ///< Cleveland et al. (1990): iterative LOESS trend + seasonal.
};

/**
 * @brief Configuration for the classical decomposition path.
 */
struct ClassicalDecompositionConfig {
    std::string trendFilter  {"moving_average"}; ///< Trend estimator. "moving_average" only for now.
    std::string seasonalType {"median"};          ///< Slot aggregation: "median" | "mean".
};

/**
 * @brief Configuration for the STL decomposition path.
 */
struct StlDecompositionConfig {
    int    nInner     {2};    ///< Inner loop iterations (trend + seasonal passes per outer step).
    int    nOuter     {1};    ///< Outer (robustness) iterations. 0 = no robustness weighting.
    int    sDegree    {1};    ///< Local polynomial degree for seasonal LOESS smoother.
    int    tDegree    {1};    ///< Local polynomial degree for trend LOESS smoother.
    double sBandwidth {0.0};  ///< Seasonal LOESS bandwidth fraction. 0 = auto (1.5 / period).
    double tBandwidth {0.0};  ///< Trend LOESS bandwidth fraction. 0 = auto (1.5 * period / n).
};

/**
 * @brief Top-level configuration for the loki_decomposition pipeline.
 */
struct DecompositionConfig {
    std::string                  gapFillStrategy   {"linear"};
    int                          gapFillMaxLength  {0};
    DecompositionMethodEnum      method            {DecompositionMethodEnum::CLASSICAL};
    int                          period            {1461};  ///< Period in samples.
    ClassicalDecompositionConfig classical         {};
    StlDecompositionConfig       stl               {};
    double                       significanceLevel {0.05};
};

// -----------------------------------------------------------------------------
//  DecompositionPlotConfig
// -----------------------------------------------------------------------------

/**
 * @brief Plot flags of the decomposition pipeline (JSON section "plots").
 */
struct DecompositionPlotConfig {
    bool decompOverlay     {true};   ///< Original series with trend overlaid.
    bool decompPanels      {true};   ///< 3-panel stacked: trend / seasonal / residual.
    bool decompDiagnostics {false};  ///< Residual diagnostics (ACF, histogram, QQ).
};

// -----------------------------------------------------------------------------
//  DecompositionAppConfig
// -----------------------------------------------------------------------------

/**
 * @brief Complete configuration of the decomposition program.
 *
 * Shared sections (workspace, input, output, plots, stats) come from the
 * base struct; DecompositionConfigLoader fills the decomposition sections.
 */
struct DecompositionAppConfig : AppConfig {
    DecompositionConfig     decomposition;
    DecompositionPlotConfig decompositionPlots;
};

} // namespace loki
