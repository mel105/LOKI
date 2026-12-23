#pragma once

#include <loki/ssa/ssaAnalyzer.hpp>
#include <loki/ssa/ssaConfig.hpp>
#include <loki/timeseries/timeSeries.hpp>

namespace loki::ssa {

/**
 * @brief Program pipeline of loki_ssa for one time series.
 *
 * Steps per series: gap filling, deseasonalization (usually none for SSA),
 * SSA analysis (SsaAnalyzer), CSV (*_ssa.csv), protocol and plots.
 *
 * CSV, protocol and plot failures are logged and do not stop the series;
 * other LOKIExceptions propagate to the caller.
 */
class SsaPipeline {
public:
    /**
     * @brief Prepares the SSA analyzer from the config.
     * @param cfg Program config; it must outlive the pipeline.
     */
    explicit SsaPipeline(const SsaAppConfig& cfg);

    /**
     * @brief Runs the whole pipeline for one series.
     * @param ts Input series (original values, may contain gaps).
     */
    void run(const TimeSeries& ts) const;

private:
    const SsaAppConfig& m_cfg;
    SsaAnalyzer         m_analyzer;
};

} // namespace loki::ssa
