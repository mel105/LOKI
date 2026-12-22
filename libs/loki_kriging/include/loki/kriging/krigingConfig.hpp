#pragma once

#include "loki/math/krigingConfig.hpp"
#include "loki/core/config.hpp"

#include <string>
#include <vector>

namespace loki {

// -----------------------------------------------------------------------------
//  KrigingPlotConfig
// -----------------------------------------------------------------------------

/**
 * @brief Plot flags of the kriging pipeline (JSON section "plots").
 */
struct KrigingPlotConfig {
    bool krigingVariogram   {true};   ///< Empirical variogram bins + fitted model curve.
    bool krigingPredictions {true};   ///< Original series + Kriging estimates + CI band.
    bool krigingCrossval    {true};   ///< LOO cross-validation errors + std error histogram.
};

// -----------------------------------------------------------------------------
//  KrigingAppConfig
// -----------------------------------------------------------------------------

/**
 * @brief Complete configuration of the kriging program.
 *
 * Shared sections (workspace, input, output, plots, stats) come from the
 * base struct; KrigingConfigLoader fills the kriging sections.
 */
struct KrigingAppConfig : AppConfig {
    KrigingConfig     kriging;
    KrigingPlotConfig krigingPlots;
};

} // namespace loki
