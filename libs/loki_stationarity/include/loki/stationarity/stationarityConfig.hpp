#pragma once

#include "loki/core/config.hpp"

#include <string>
#include <vector>

namespace loki {

// -----------------------------------------------------------------------------
//  StationarityConfig  (sub-configs defined outside to avoid GCC 13 aggregate init bug)
// -----------------------------------------------------------------------------

struct AdfConfig {
    std::string trendType         {"constant"};  // "none" | "constant" | "trend"
    int         maxLags           {-1};          // -1 = auto via AIC/BIC
    std::string lagSelection      {"aic"};       // "aic" | "bic" | "fixed"
    double      significanceLevel {0.05};
};

struct KpssConfig {
    std::string trendType         {"level"};     // "level" | "trend"
    int         lags              {-1};          // -1 = auto (Newey-West bandwidth)
    double      significanceLevel {0.05};
};

struct PpConfig {
    std::string trendType         {"constant"};  // "none" | "constant" | "trend"
    int         lags              {-1};          // -1 = auto (Newey-West bandwidth)
    double      significanceLevel {0.05};
};

struct StationarityDifferencingConfig {
    bool apply {false};
    int  order {1};
};

struct StationarityTestsConfig {
    bool       adfEnabled      {true};
    bool       kpssEnabled     {true};
    bool       ppEnabled       {true};
    bool       runsTestEnabled {true};
    AdfConfig  adf             {};
    KpssConfig kpss            {};
    PpConfig   pp              {};
};

/**
 * @brief Top-level configuration for the loki_stationarity pipeline.
 */
struct StationarityConfig {
    std::string                    gapFillStrategy   {"linear"};
    int                            gapFillMaxLength  {0};
    DeseasonalizationConfig        deseasonalization {};
    StationarityDifferencingConfig differencing      {};
    StationarityTestsConfig        tests             {};
    double                         significanceLevel {0.05};
};

// -----------------------------------------------------------------------------
//  StationarityAppConfig
// -----------------------------------------------------------------------------

/**
 * @brief Complete configuration of the stationarity program.
 *
 * Shared sections (workspace, input, output, plots, stats) come from the
 * base struct; StationarityConfigLoader fills the stationarity sections.
 */
struct StationarityAppConfig : AppConfig {
    StationarityConfig stationarity;
};

} // namespace loki
