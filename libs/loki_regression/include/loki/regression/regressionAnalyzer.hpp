#pragma once

#include <loki/regression/plotRegression.hpp>
#include <loki/regression/regressionConfig.hpp>
#include <loki/regression/regressionDiagnostics.hpp>
#include <loki/timeseries/gapFiller.hpp>
#include <loki/timeseries/timeSeries.hpp>

namespace loki::regression {

/**
 * @brief Regression pipeline for one time series.
 *
 * Steps per series: gap filling, model fit (method from the config),
 * diagnostics (ANOVA, influence, VIF, Breusch-Pagan), optional prediction,
 * CSV export (*_regression.csv, *_prediction.csv), protocol and plots.
 *
 * Failures of gap filling or of the fit are logged and the series is skipped;
 * failures of diagnostics, prediction, CSV, protocol and plots are logged and
 * the remaining steps still run.
 */
class RegressionAnalyzer {
public:
    /**
     * @brief Prepares the gap filler, plotter and diagnostics from the config.
     * @param cfg Program config; it must outlive the analyzer.
     */
    explicit RegressionAnalyzer(const RegressionAppConfig& cfg);

    /**
     * @brief Runs the whole pipeline for one series.
     * @param ts Input series (original values, may contain gaps).
     */
    void run(const TimeSeries& ts) const;

private:
    const RegressionAppConfig& m_cfg;
    GapFiller::Config          m_gapFillerCfg;
    PlotRegression             m_plotter;
    RegressionDiagnostics      m_diag;
};

} // namespace loki::regression
