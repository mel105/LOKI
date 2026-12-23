#pragma once

#include <loki/arima/arimaAnalyzer.hpp>
#include <loki/arima/arimaConfig.hpp>
#include <loki/timeseries/timeSeries.hpp>

namespace loki::arima {

/**
 * @brief Program pipeline of loki_arima for one time series.
 *
 * Steps per series: gap filling, deseasonalization, ARIMA analysis
 * (ArimaAnalyzer: differencing, order selection, fit, Ljung-Box), optional
 * forecast, CSV (*_arima.csv), protocol and plots.
 *
 * CSV, protocol and plot failures are logged and do not stop the series;
 * other LOKIExceptions propagate to the caller.
 */
class ArimaPipeline {
public:
    /**
     * @brief Prepares the ARIMA analyzer from the config.
     * @param cfg Program config; it must outlive the pipeline.
     */
    explicit ArimaPipeline(const ArimaAppConfig& cfg);

    /**
     * @brief Runs the whole pipeline for one series.
     * @param ts Input series (original values, may contain gaps).
     */
    void run(const TimeSeries& ts) const;

private:
    const ArimaAppConfig& m_cfg;
    ArimaAnalyzer         m_analyzer;
};

} // namespace loki::arima
