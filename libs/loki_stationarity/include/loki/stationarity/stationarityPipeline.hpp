#pragma once

#include <loki/stationarity/stationarityAnalyzer.hpp>
#include <loki/stationarity/stationarityConfig.hpp>
#include <loki/timeseries/timeSeries.hpp>

namespace loki::stationarity {

/**
 * @brief Program pipeline of loki_stationarity for one time series.
 *
 * Steps per series: gap filling, deseasonalization, optional differencing,
 * stationarity tests (StationarityAnalyzer), CSV (*_stationarity.csv),
 * protocol and residual plots.
 *
 * A series that is too short after preprocessing is skipped with a warning.
 * CSV, protocol and plot failures are logged and do not stop the series;
 * other LOKIExceptions propagate to the caller.
 */
class StationarityPipeline {
public:
    /**
     * @brief Prepares the test engine from the config.
     * @param cfg Program config; it must outlive the pipeline.
     */
    explicit StationarityPipeline(const StationarityAppConfig& cfg);

    /**
     * @brief Runs the whole pipeline for one series.
     * @param ts Input series (original values, may contain gaps).
     */
    void run(const TimeSeries& ts) const;

private:
    const StationarityAppConfig& m_cfg;
    StationarityAnalyzer         m_analyzer;
};

} // namespace loki::stationarity
