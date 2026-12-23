#include <loki/stationarity/stationarityPipeline.hpp>

#include <loki/core/exceptions.hpp>
#include <loki/core/logger.hpp>
#include <loki/io/plot.hpp>
#include <loki/stats/descriptive.hpp>
#include <loki/stats/hypothesis.hpp>
#include <loki/timeseries/deseasonalizer.hpp>
#include <loki/timeseries/gapFiller.hpp>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <limits>
#include <string>
#include <vector>

using namespace loki;

namespace loki::stationarity {

namespace {

// ----------------------------------------------------------------------------
//  Apply first-order or seasonal differencing
// ----------------------------------------------------------------------------

std::vector<double>
applyDifferencing(const std::vector<double>& vals, int order)
{
    std::vector<double> d = vals;
    for (int pass = 0; pass < order; ++pass) {
        d = loki::stats::diff(d, loki::NanPolicy::SKIP);
    }
    return d;
}

// ----------------------------------------------------------------------------
//  CSV export
//  Columns: mjd;original;residual;diff1;diff2
// ----------------------------------------------------------------------------

void writeCsv(const std::filesystem::path&      csvDir,
                     const loki::TimeSeries&            ts,
                     const std::vector<double>&         residuals,
                     const std::vector<double>&         diff1,
                     const std::vector<double>&         diff2)
{
    const auto& m    = ts.metadata();
    std::string base = m.stationId;
    if (!m.componentName.empty()) {
        if (!base.empty()) base += "_";
        base += m.componentName;
    }
    if (base.empty()) base = "series";

    const std::filesystem::path outPath = csvDir / (base + "_stationarity.csv");
    std::ofstream csv(outPath);
    if (!csv.is_open()) {
        LOKI_WARNING("writeCsv: cannot open: " + outPath.string());
        return;
    }

    csv << "mjd;original;residual;diff1;diff2\n"
        << std::fixed << std::setprecision(10);

    const std::size_t n = ts.size();
    for (std::size_t i = 0; i < n; ++i) {
        const double orig  = ts[i].value;
        const double resid = (i < residuals.size())
            ? residuals[i] : std::numeric_limits<double>::quiet_NaN();
        const double d1 = (i < diff1.size())
            ? diff1[i] : std::numeric_limits<double>::quiet_NaN();
        const double d2 = (i < diff2.size())
            ? diff2[i] : std::numeric_limits<double>::quiet_NaN();

        csv << ts[i].time.mjd() << ";" << orig << ";"
            << resid << ";" << d1 << ";" << d2 << "\n";
    }
    LOKI_INFO("CSV written: " + outPath.string());
}

// ----------------------------------------------------------------------------
//  Protocol
// ----------------------------------------------------------------------------

void writeProtocol(const std::filesystem::path&                protDir,
                          const loki::TimeSeries&                     ts,
                          const loki::stationarity::StationarityResult& result,
                          const std::string&                          deseasonStrategy,
                          bool                                        differencingApplied,
                          int                                         differencingOrder)
{
    std::filesystem::create_directories(protDir);

    const auto& m    = ts.metadata();
    std::string base = m.stationId;
    if (!m.componentName.empty()) {
        if (!base.empty()) base += "_";
        base += m.componentName;
    }
    if (base.empty()) base = "series";

    const std::filesystem::path outPath =
        protDir / ("stationarity_" + base + "_protocol.txt");
    std::ofstream prot(outPath);
    if (!prot.is_open()) {
        LOKI_WARNING("writeProtocol: cannot open: " + outPath.string());
        return;
    }

    auto fmtD = [](double v, int prec = 6) -> std::string {
        if (std::isnan(v)) return "       NaN";
        std::ostringstream oss;
        oss << std::fixed << std::setprecision(prec) << v;
        return oss.str();
    };

    prot << "=======================================================\n"
         << "  LOKI -- Stationarity Analysis Protocol\n"
         << "=======================================================\n\n"
         << "Series:               " << base << "\n"
         << "Observations (n):     " << result.n << "\n"
         << "Deseasonalization:    " << deseasonStrategy << "\n"
         << "Differencing applied: " << (differencingApplied ? "yes" : "no") << "\n";
    if (differencingApplied) {
        prot << "Differencing order:   " << differencingOrder << "\n";
    }
    prot << "\n";

    // ADF
    if (result.adf.has_value()) {
        const auto& a = *result.adf;
        prot << "--- ADF Test (Augmented Dickey-Fuller) ---\n"
             << "  H0: unit root present (non-stationary)\n"
             << "  Trend type:   " << a.trendType << "\n"
             << "  Lags used:    " << a.lags << "\n"
             << "  Statistic:    " << fmtD(a.statistic) << "\n"
             << "  CV 1%:        " << fmtD(a.critVal1pct) << "\n"
             << "  CV 5%:        " << fmtD(a.critVal5pct) << "\n"
             << "  CV 10%:       " << fmtD(a.critVal10pct) << "\n"
             << "  Verdict:      " << (a.rejected ? "REJECT H0 (stationary)" : "fail to reject H0 (unit root)") << "\n\n";
    }

    // PP
    if (result.pp.has_value()) {
        const auto& p = *result.pp;
        prot << "--- PP Test (Phillips-Perron) ---\n"
             << "  H0: unit root present (non-stationary)\n"
             << "  Trend type:   " << p.trendType << "\n"
             << "  NW lags:      " << p.lags << "\n"
             << "  Statistic:    " << fmtD(p.statistic) << "\n"
             << "  CV 1%:        " << fmtD(p.critVal1pct) << "\n"
             << "  CV 5%:        " << fmtD(p.critVal5pct) << "\n"
             << "  CV 10%:       " << fmtD(p.critVal10pct) << "\n"
             << "  Verdict:      " << (p.rejected ? "REJECT H0 (stationary)" : "fail to reject H0 (unit root)") << "\n\n";
    }

    // KPSS
    if (result.kpss.has_value()) {
        const auto& k = *result.kpss;
        prot << "--- KPSS Test (Kwiatkowski-Phillips-Schmidt-Shin) ---\n"
             << "  H0: series is stationary\n"
             << "  Trend type:   " << k.trendType << "\n"
             << "  NW lags:      " << k.lags << "\n"
             << "  Statistic:    " << fmtD(k.statistic) << "\n"
             << "  CV 1%:        " << fmtD(k.critVal1pct) << "\n"
             << "  CV 5%:        " << fmtD(k.critVal5pct) << "\n"
             << "  CV 10%:       " << fmtD(k.critVal10pct) << "\n"
             << "  Verdict:      " << (k.rejected ? "REJECT H0 (non-stationary)" : "fail to reject H0 (stationary)") << "\n\n";
    }

    // Runs test
    if (result.runsTest.has_value()) {
        const auto& rt = *result.runsTest;
        prot << "--- Runs Test (supplementary) ---\n"
             << "  H0: series is random\n"
             << "  Statistic:    " << fmtD(rt.statistic) << "\n"
             << "  p-value:      " << fmtD(rt.pValue) << "\n"
             << "  Verdict:      " << (rt.rejected ? "REJECT H0 (serial dependence)" : "fail to reject H0 (random)") << "\n\n";
    }

    // Joint conclusion
    prot << "=======================================================\n"
         << "  JOINT CONCLUSION\n"
         << "=======================================================\n"
         << "  Stationary:           " << (result.isStationary ? "YES" : "NO") << "\n"
         << "  Recommended d:        " << result.recommendedDiff << "\n\n"
         << "  " << result.conclusion << "\n\n"
         << "=======================================================\n";

    LOKI_INFO("Protocol written: " + outPath.string());
}

// ----------------------------------------------------------------------------
//  Log test results
// ----------------------------------------------------------------------------

void logResult(const loki::stationarity::StationarityResult& result)
{
    auto fmtD = [](double v) -> std::string {
        if (std::isnan(v)) return "NaN";
        std::ostringstream oss;
        oss << std::fixed << std::setprecision(5) << v;
        return oss.str();
    };

    if (result.adf.has_value()) {
        const auto& a = *result.adf;
        LOKI_INFO("ADF(" + a.trendType + ", lags=" + std::to_string(a.lags)
                  + "): tau=" + fmtD(a.statistic)
                  + "  cv5%=" + fmtD(a.critVal5pct)
                  + (a.rejected ? "  -> REJECT H0" : "  -> fail to reject H0"));
    }
    if (result.pp.has_value()) {
        const auto& p = *result.pp;
        LOKI_INFO("PP(" + p.trendType + ", lags=" + std::to_string(p.lags)
                  + "): Zt=" + fmtD(p.statistic)
                  + "  cv5%=" + fmtD(p.critVal5pct)
                  + (p.rejected ? "  -> REJECT H0" : "  -> fail to reject H0"));
    }
    if (result.kpss.has_value()) {
        const auto& k = *result.kpss;
        LOKI_INFO("KPSS(" + k.trendType + ", lags=" + std::to_string(k.lags)
                  + "): eta=" + fmtD(k.statistic)
                  + "  cv5%=" + fmtD(k.critVal5pct)
                  + (k.rejected ? "  -> REJECT H0" : "  -> fail to reject H0"));
    }
    if (result.runsTest.has_value()) {
        const auto& rt = *result.runsTest;
        LOKI_INFO("Runs test: z=" + fmtD(rt.statistic)
                  + "  p=" + fmtD(rt.pValue)
                  + (rt.rejected ? "  -> REJECT H0" : "  -> fail to reject H0"));
    }
    LOKI_INFO("Conclusion: " + result.conclusion);
}

} // namespace

// ----------------------------------------------------------------------------
//  StationarityPipeline
// ----------------------------------------------------------------------------

StationarityPipeline::StationarityPipeline(const StationarityAppConfig& cfg)
    : m_cfg{cfg}
    , m_analyzer{cfg.stationarity}
{
}

void StationarityPipeline::run(const TimeSeries& ts) const
{
    const auto& cfg = m_cfg;
    const StationarityConfig& stCfg = cfg.stationarity;
    const std::string name = ts.metadata().stationId.empty()
        ? ts.metadata().componentName
        : ts.metadata().stationId + "_" + ts.metadata().componentName;

    LOKI_INFO("--- Processing series: " + name
              + "  n=" + std::to_string(ts.size()) + " ---");

    // Step 1: Gap filling.
    loki::GapFiller::Config gfCfg;
    {
        const std::string& s = stCfg.gapFillStrategy;
        if      (s == "forward_fill") gfCfg.strategy = loki::GapFiller::Strategy::FORWARD_FILL;
        else if (s == "mean")         gfCfg.strategy = loki::GapFiller::Strategy::MEAN;
        else if (s == "spline")       gfCfg.strategy = loki::GapFiller::Strategy::SPLINE;
        else if (s == "none")         gfCfg.strategy = loki::GapFiller::Strategy::NONE;
        else                          gfCfg.strategy = loki::GapFiller::Strategy::LINEAR;
    }
    gfCfg.maxFillLength = static_cast<std::size_t>(
        std::max(0, stCfg.gapFillMaxLength));
    loki::GapFiller gapFiller(gfCfg);
    const loki::TimeSeries filled = gapFiller.fill(ts);

    // Step 2: Deseasonalize.
    const loki::Deseasonalizer::Result dsResult =
        loki::Deseasonalizer::run(filled, stCfg.deseasonalization);

    const std::vector<double>& residuals = dsResult.residuals;

    LOKI_INFO("Deseasonalization: strategy="
              + stCfg.deseasonalization.strategy
              + "  residuals n=" + std::to_string(residuals.size()));

    // Step 3: Optional differencing on residuals.
    std::vector<double> analysisVals = residuals;
    if (stCfg.differencing.apply && stCfg.differencing.order >= 1) {
        analysisVals = applyDifferencing(residuals, stCfg.differencing.order);
        LOKI_INFO("Differencing applied: order=" +
                  std::to_string(stCfg.differencing.order) +
                  "  n after=" + std::to_string(analysisVals.size()));
    }

    // Precompute diff1 and diff2 for CSV export.
    std::vector<double> diff1, diff2;
    try {
        diff1 = loki::stats::diff(residuals, loki::NanPolicy::SKIP);
    } catch (const loki::LOKIException&) {}
    try {
        if (!diff1.empty())
            diff2 = loki::stats::diff(diff1, loki::NanPolicy::SKIP);
    } catch (const loki::LOKIException&) {}

    // Step 4: Stationarity tests.
    if (analysisVals.size() < 10) {
        LOKI_WARNING("Series too short for stationarity tests after preprocessing (n="
                     + std::to_string(analysisVals.size()) + "). Skipping.");
        return;
    }

    const loki::stationarity::StationarityResult stResult =
        m_analyzer.analyze(analysisVals);

    logResult(stResult);

    // Step 5: CSV.
    try {
        writeCsv(cfg.csvDir, ts, residuals, diff1, diff2);
    } catch (const loki::LOKIException& ex) {
        LOKI_ERROR(std::string("CSV export failed: ") + ex.what());
    }

    // Step 6: Protocol.
    try {
        writeProtocol(cfg.protocolsDir, ts, stResult,
                      stCfg.deseasonalization.strategy,
                      stCfg.differencing.apply,
                      stCfg.differencing.order);
    } catch (const loki::LOKIException& ex) {
        LOKI_ERROR(std::string("Protocol failed: ") + ex.what());
    }

    // Step 7: Plots on residuals.
    try {
        loki::Plot corePlot(cfg);
        // Build a residual TimeSeries for the plot functions.
        loki::SeriesMetadata resMeta = ts.metadata();
        resMeta.componentName += "_residuals";
        loki::TimeSeries resSeries(resMeta);
        resSeries.reserve(filled.size());
        for (std::size_t i = 0; i < filled.size(); ++i) {
            const double v = (i < residuals.size())
                ? residuals[i] : std::numeric_limits<double>::quiet_NaN();
            resSeries.append(filled[i].time, v, filled[i].flag);
        }

        if (cfg.plots.timeSeries) corePlot.timeSeries(resSeries);
        if (cfg.plots.acf)        corePlot.acf(resSeries);
        if (cfg.plots.histogram)  corePlot.histogram(resSeries);
        if (cfg.plots.qqPlot)     corePlot.qqPlot(resSeries);

        // PACF plot (new -- stationarity-specific).
        if (cfg.plots.pacfPlot) {
            corePlot.pacf(resSeries);
        }

    } catch (const loki::LOKIException& ex) {
        LOKI_ERROR(std::string("Plotting failed: ") + ex.what());
    }
}

} // namespace loki::stationarity
