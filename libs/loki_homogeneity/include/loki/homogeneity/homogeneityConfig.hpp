#pragma once

#include "loki/outlier/outlierConfig.hpp"
#include "loki/core/config.hpp"

#include <string>
#include <vector>

namespace loki {

// -----------------------------------------------------------------------------
//  GapFillingConfig
// -----------------------------------------------------------------------------

struct GapFillingConfig {
    std::string strategy{"linear"};
    int         maxFillLength{0};
    double      gapThresholdFactor{1.5};
    int         minSeriesYears{10};
};

// -----------------------------------------------------------------------------
//  OutlierFilterConfig
// -----------------------------------------------------------------------------

struct OutlierFilterConfig {
    bool        enabled{false};
    std::string method{"mad_bounds"};
    double      madMultiplier{5.0};
    double      iqrMultiplier{1.5};
    double      zscoreThreshold{3.0};
    std::string replacementStrategy{"linear"};
    int         maxFillLength{0};
};

// -----------------------------------------------------------------------------
//  DetectionConfig
// -----------------------------------------------------------------------------

struct SnhtSection {
    int      nPermutations{999};
    uint64_t seed{0};
};

struct PeltSection {
    std::string penaltyType{"bic"};   ///< "bic" | "aic" | "mbic" | "fixed"
    double      fixedPenalty{0.0};
    int         minSegmentLength{2};
};

struct BocpdSection {
    double hazardLambda{250.0};
    double priorMean{0.0};
    double priorVar{1.0};
    double priorAlpha{1.0};
    double priorBeta{1.0};
    double threshold{0.5};
    int    minSegmentLength{30};
};

struct DetectionConfig {
    std::string  method{"yao_davis"};  ///< "yao_davis" | "snht" | "pelt" | "bocpd"
    int          minSegmentPoints{60};
    double       minSegmentSeconds{0.0};
    std::string  minSegmentDuration{""};
    double       significanceLevel{0.05};
    double       acfDependenceLimit{0.2};
    bool         correctForDependence{true};
    SnhtSection  snht{};
    PeltSection  pelt{};
    BocpdSection bocpd{};
};

// -----------------------------------------------------------------------------
//  HomogeneityConfig
// -----------------------------------------------------------------------------

struct HomogeneityConfig {
    bool                    applyGapFilling{true};
    GapFillingConfig        gapFilling{};
    OutlierFilterConfig     preOutlier{};
    DeseasonalizationConfig deseasonalization{};
    OutlierFilterConfig     postOutlier{};
    DetectionConfig         detection{};
    bool                    applyAdjustment{true};
    std::string             adjustmentReference{"last"};  ///< "first" | "last"
};

// -----------------------------------------------------------------------------
//  HomogeneityPlotConfig
// -----------------------------------------------------------------------------

/**
 * @brief Plot flags of the homogeneity pipeline (JSON section "plots").
 */
struct HomogeneityPlotConfig {
    bool changePoints     {true};
    bool shiftMagnitudes  {true};
    bool correctionCurve  {true};
};

// -----------------------------------------------------------------------------
//  HomogeneityAppConfig
// -----------------------------------------------------------------------------

/**
 * @brief Complete configuration of the homogeneity program.
 *
 * Shared sections (workspace, input, output, plots, stats) come from the
 * base struct; HomogeneityConfigLoader fills the homogeneity sections.
 * Derives from OutlierAppConfig because PlotHomogeneity delegates to
 * outlier::PlotOutlier, which needs the outlier sections.
 */
struct HomogeneityAppConfig : OutlierAppConfig {
    HomogeneityConfig     homogeneity;
    HomogeneityPlotConfig homogeneityPlots;
};

} // namespace loki
