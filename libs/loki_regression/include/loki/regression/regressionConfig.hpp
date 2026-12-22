#pragma once

#include "loki/core/config.hpp"

#include <string>
#include <vector>

namespace loki {

// -----------------------------------------------------------------------------
//  RegressionMethod
// -----------------------------------------------------------------------------

enum class RegressionMethodEnum {
    LINEAR,
    POLYNOMIAL,
    HARMONIC,
    TREND,
    ROBUST,
    CALIBRATION,
    NONLINEAR
};

// -----------------------------------------------------------------------------
//  NonlinearModel
// -----------------------------------------------------------------------------

enum class NonlinearModelEnum {
    EXPONENTIAL,  ///< a * exp(b * x)
    LOGISTIC,     ///< L / (1 + exp(-k * (x - x0)))
    GAUSSIAN      ///< A * exp(-((x - mu)^2) / (2 * sigma^2))
};

// -----------------------------------------------------------------------------
//  NonlinearConfig  (defined outside RegressionConfig to avoid GCC 13 bug)
// -----------------------------------------------------------------------------

/**
 * @brief Configuration for NonlinearRegressor (Levenberg-Marquardt).
 */
struct NonlinearConfig {
    NonlinearModelEnum  model          {NonlinearModelEnum::EXPONENTIAL};
    std::vector<double> initialParams  {};
    int                 maxIterations  {100};
    double              gradTol        {1.0e-8};
    double              stepTol        {1.0e-8};
    double              lambdaInit     {1.0e-3};
    double              lambdaFactor   {10.0};
    double              confidenceLevel{0.95};
};

// -----------------------------------------------------------------------------
//  RegressionConfig  (sub-configs defined outside to avoid GCC 13 aggregate init bug)
// -----------------------------------------------------------------------------

struct RegressionGapFillingConfig {
    std::string strategy{"linear"};
    int         maxFillLength{0};
};

/**
 * @brief Top-level configuration for the loki_regression pipeline.
 */
struct RegressionConfig {
    RegressionGapFillingConfig gapFilling{};
    RegressionMethodEnum       method{RegressionMethodEnum::LINEAR};
    int                        polynomialDegree{1};
    int                        harmonicTerms{2};
    double                     period{365.25};
    bool                       robust{false};
    int                        robustIterations{10};
    std::string                robustWeightFn{"bisquare"};
    bool                       computePrediction{false};
    double                     predictionHorizon{0.0};
    double                     confidenceLevel{0.95};
    double                     significanceLevel{0.05};
    int                        cvFolds{10};
    NonlinearConfig            nonlinear{};
};

// -----------------------------------------------------------------------------
//  RegressionPlotConfig
// -----------------------------------------------------------------------------

/**
 * @brief Plot flags of the regression pipeline (JSON section "plots").
 */
struct RegressionPlotConfig {
    bool regressionOverlay       {true};
    bool regressionResiduals     {true};
    bool regressionCdfPlot       {false};
    bool regressionQqBands       {true};
    bool regressionResidualAcf   {false};
    bool regressionResidualHist  {false};
    bool regressionInfluence     {false};
    bool regressionLeverage      {false};
};

// -----------------------------------------------------------------------------
//  RegressionAppConfig
// -----------------------------------------------------------------------------

/**
 * @brief Complete configuration of the regression program.
 *
 * Shared sections (workspace, input, output, plots, stats) come from the
 * base struct; RegressionConfigLoader fills the regression sections.
 */
struct RegressionAppConfig : AppConfig {
    RegressionConfig     regression;
    RegressionPlotConfig regressionPlots;
};

} // namespace loki
