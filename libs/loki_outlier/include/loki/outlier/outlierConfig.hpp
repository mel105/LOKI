#pragma once

#include "loki/core/config.hpp"

#include <string>
#include <vector>

namespace loki {

// -----------------------------------------------------------------------------
//  OutlierConfig
// -----------------------------------------------------------------------------

struct OutlierConfig {

    struct DeseasonalizationSection {
        std::string strategy{"none"};
        int         maWindowSize{365};
        int         medianYearMinYears{5};
    };

    struct DetectionSection {
        std::string method{"mad"};
        double      iqrMultiplier{1.5};
        double      madMultiplier{3.0};
        double      zscoreThreshold{3.0};
    };

    struct ReplacementSection {
        std::string strategy{"linear"};
        int         maxFillLength{0};
    };

    struct HatMatrixSection {
        int    arOrder           {5};
        double significanceLevel {0.05};
        bool   enabled           {true};
    };

    DeseasonalizationSection deseasonalization{};
    DetectionSection         detection{};
    ReplacementSection       replacement{};
    HatMatrixSection         hatMatrix{};
};

// -----------------------------------------------------------------------------
//  OutlierPlotConfig
// -----------------------------------------------------------------------------

/**
 * @brief Plot flags of the outlier pipeline (JSON section "plots").
 */
struct OutlierPlotConfig {
    bool originalSeries      {true};
    bool adjustedSeries      {true};
    bool homogComparison     {true};
    bool deseasonalized      {true};
    bool seasonalOverlay     {true};
    bool residualsWithBounds {true};
    bool outlierOverlay      {false};
    bool leveragePlot        {true};   ///< DEH leverage vs time (HatMatrixDetector).
};

// -----------------------------------------------------------------------------
//  OutlierAppConfig
// -----------------------------------------------------------------------------

/**
 * @brief Complete configuration of the outlier program.
 *
 * Shared sections (workspace, input, output, plots, stats) come from the
 * base struct; OutlierConfigLoader fills the outlier sections.
 */
struct OutlierAppConfig : AppConfig {
    OutlierConfig     outlier;
    OutlierPlotConfig outlierPlots;
};

} // namespace loki
