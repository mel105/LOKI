#include <loki/arima/arimaPipeline.hpp>

#include <loki/arima/arimaForecaster.hpp>
#include <loki/arima/plotArima.hpp>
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

namespace loki::arima {

namespace {

// ----------------------------------------------------------------------------
//  CSV export
//  Columns: mjd;original;residual;fitted;forecast;lower95;upper95
// ----------------------------------------------------------------------------

void writeCsv(const std::filesystem::path&         csvDir,
                     const loki::TimeSeries&               ts,
                     const loki::TimeSeries&               filled,
                     const std::vector<double>&            residuals,
                     const std::vector<double>&            fitted,
                     const std::vector<double>&            forecastVals,
                     const std::vector<double>&            lower95,
                     const std::vector<double>&            upper95)
{
    const auto& m    = ts.metadata();
    std::string base = m.stationId;
    if (!m.componentName.empty()) {
        if (!base.empty()) base += "_";
        base += m.componentName;
    }
    if (base.empty()) base = "series";

    const std::filesystem::path outPath = csvDir / (base + "_arima.csv");
    std::ofstream csv(outPath);
    if (!csv.is_open()) {
        LOKI_WARNING("writeCsv: cannot open: " + outPath.string());
        return;
    }

    csv << "mjd;original;residual;fitted;forecast;lower95;upper95\n"
        << std::fixed << std::setprecision(10);

    constexpr double NaN = std::numeric_limits<double>::quiet_NaN();
    // Gap filling can insert epochs, so original values are matched by time.
    // Differencing and lags shorten the model output at its beginning.
    const std::size_t n       = filled.size();
    const std::size_t nModel  = std::min(n, std::min(residuals.size(), fitted.size()));
    const std::size_t offset  = n - nModel;
    std::size_t next = 0;

    for (std::size_t i = 0; i < n; ++i) {
        const double mjd = filled[i].time.mjd();
        while (next < ts.size() && ts[next].time.mjd() < mjd) ++next;
        const bool   seen  = next < ts.size() && ts[next].time.mjd() == mjd;
        const double orig  = seen          ? ts[next].value        : NaN;
        const double resid = (i >= offset) ? residuals[i - offset] : NaN;
        const double fit   = (i >= offset) ? fitted[i - offset]    : NaN;
        csv << mjd << ";" << orig << ";"
            << resid << ";" << fit << ";nan;nan;nan\n";
    }

    // Append forecast rows beyond observed period
    for (std::size_t i = 0; i < forecastVals.size(); ++i) {
        // No MJD for forecast steps; use NaN for time
        csv << "nan;nan;nan;nan;"
            << forecastVals[i] << ";"
            << lower95[i] << ";"
            << upper95[i] << "\n";
    }

    LOKI_INFO("CSV written: " + outPath.string());
}

// ----------------------------------------------------------------------------
//  Protocol
// ----------------------------------------------------------------------------

void writeProtocol(const std::filesystem::path&        protDir,
                           const loki::TimeSeries&              ts,
                           const loki::arima::ArimaResult&      result,
                           const loki::arima::ForecastResult&   fcResult,
                           const std::string&                   deseasonStrategy)
{
    std::filesystem::create_directories(protDir);

    const auto& m    = ts.metadata();
    std::string base = m.stationId;
    if (!m.componentName.empty()) {
        if (!base.empty()) base += "_";
        base += m.componentName;
    }
    if (base.empty()) base = "series";

    const std::filesystem::path outPath = protDir / (base + "_arima.txt");
    std::ofstream prot(outPath);
    if (!prot.is_open()) {
        LOKI_WARNING("writeProtocol: cannot open: " + outPath.string());
        return;
    }

    auto fmtD = [](double v) {
        std::ostringstream oss;
        oss << std::fixed << std::setprecision(6) << v;
        return oss.str();
    };

    prot << "=== LOKI ARIMA Protocol ===\n\n";
    prot << "Station:           " << m.stationId << "\n";
    prot << "Component:         " << m.componentName << "\n";
    prot << "Deseasonalization: " << deseasonStrategy << "\n\n";

    prot << "--- MODEL ORDER ---\n";
    prot << "ARIMA(" << result.order.p << "," << result.order.d << "," << result.order.q << ")";
    if (result.seasonal.s > 0) {
        prot << "(" << result.seasonal.P << "," << result.seasonal.D
             << "," << result.seasonal.Q << ")[" << result.seasonal.s << "]";
    }
    prot << "\n";
    prot << "Method: " << result.method << "\n";
    prot << "n (fit): " << result.n << "\n\n";

    prot << "--- COEFFICIENTS ---\n";
    prot << "Intercept: " << fmtD(result.intercept) << "\n";
    for (std::size_t i = 0; i < result.arCoeffs.size(); ++i) {
        prot << "AR(lag=" << result.arLags[i] << "): " << fmtD(result.arCoeffs[i]) << "\n";
    }
    for (std::size_t i = 0; i < result.maCoeffs.size(); ++i) {
        prot << "MA(lag=" << result.maLags[i] << "): " << fmtD(result.maCoeffs[i]) << "\n";
    }
    prot << "\n";

    prot << "--- DIAGNOSTICS ---\n";
    prot << "sigma2:  " << fmtD(result.sigma2) << "\n";
    prot << "logLik:  " << fmtD(result.logLik) << "\n";
    prot << "AIC:     " << fmtD(result.aic) << "\n";
    prot << "BIC:     " << fmtD(result.bic) << "\n\n";

    if (!fcResult.forecast.empty()) {
        prot << "--- FORECAST ---\n";
        prot << "Horizon: " << fcResult.horizon << " steps\n";
        for (int h = 0; h < fcResult.horizon; ++h) {
            prot << "h+" << (h + 1)
                 << ":  " << fmtD(fcResult.forecast[static_cast<std::size_t>(h)])
                 << "  [" << fmtD(fcResult.lower95[static_cast<std::size_t>(h)])
                 << ", "  << fmtD(fcResult.upper95[static_cast<std::size_t>(h)])
                 << "]\n";
        }
    }

    LOKI_INFO("Protocol written: " + outPath.string());
}

// ----------------------------------------------------------------------------
//  Log result to console
// ----------------------------------------------------------------------------

void logResult(const loki::arima::ArimaResult& result)
{
    auto fmtD = [](double v) {
        std::ostringstream oss;
        oss << std::fixed << std::setprecision(6) << v;
        return oss.str();
    };

    LOKI_INFO("ARIMA(" + std::to_string(result.order.p)
              + "," + std::to_string(result.order.d)
              + "," + std::to_string(result.order.q) + ")"
              + (result.seasonal.s > 0
                  ? ("(" + std::to_string(result.seasonal.P)
                     + "," + std::to_string(result.seasonal.D)
                     + "," + std::to_string(result.seasonal.Q)
                     + ")[" + std::to_string(result.seasonal.s) + "]")
                  : "")
              + "  n=" + std::to_string(result.n)
              + "  sigma2=" + fmtD(result.sigma2)
              + "  AIC=" + fmtD(result.aic)
              + "  BIC=" + fmtD(result.bic));

    for (std::size_t i = 0; i < result.arCoeffs.size(); ++i) {
        LOKI_INFO("  AR(lag=" + std::to_string(result.arLags[i])
                  + ") = " + fmtD(result.arCoeffs[i]));
    }
    for (std::size_t i = 0; i < result.maCoeffs.size(); ++i) {
        LOKI_INFO("  MA(lag=" + std::to_string(result.maLags[i])
                  + ") = " + fmtD(result.maCoeffs[i]));
    }
}

// ----------------------------------------------------------------------------
//  Determine forecast horizon in samples
// ----------------------------------------------------------------------------

int forecastHorizonSamples(double horizonDays,
                                   const loki::TimeSeries& ts)
{
    if (ts.size() < 2) { return 0; }
    // Estimate step from first two observations
    const double stepDays = ts[1].time.mjd() - ts[0].time.mjd();
    if (stepDays <= 0.0) { return 0; }
    return std::max(1, static_cast<int>(std::round(horizonDays / stepDays)));
}

} // namespace

// ----------------------------------------------------------------------------
//  ArimaPipeline
// ----------------------------------------------------------------------------

ArimaPipeline::ArimaPipeline(const ArimaAppConfig& cfg)
    : m_cfg{cfg}
    , m_analyzer{cfg.arima}
{
}

void ArimaPipeline::run(const TimeSeries& ts) const
{
    const auto& cfg = m_cfg;
    const ArimaConfig& arimaCfg = cfg.arima;
    const std::string name = ts.metadata().stationId.empty()
        ? ts.metadata().componentName
        : ts.metadata().stationId + "_" + ts.metadata().componentName;

    LOKI_INFO("--- Processing series: " + name
              + "  n=" + std::to_string(ts.size()) + " ---");

    // Step 1: Gap filling
    loki::GapFiller::Config gfCfg;
    {
        const std::string& s = arimaCfg.gapFillStrategy;
        if      (s == "forward_fill") gfCfg.strategy = loki::GapFiller::Strategy::FORWARD_FILL;
        else if (s == "mean")         gfCfg.strategy = loki::GapFiller::Strategy::MEAN;
        else if (s == "spline")       gfCfg.strategy = loki::GapFiller::Strategy::SPLINE;
        else if (s == "none")         gfCfg.strategy = loki::GapFiller::Strategy::NONE;
        else                          gfCfg.strategy = loki::GapFiller::Strategy::LINEAR;
    }
    gfCfg.maxFillLength = static_cast<std::size_t>(
        std::max(0, arimaCfg.gapFillMaxLength));
    loki::GapFiller gapFiller(gfCfg);
    const loki::TimeSeries filled = (gfCfg.strategy == loki::GapFiller::Strategy::NONE)
        ? ts
        : gapFiller.fill(ts);

    // Step 2: Deseasonalize
    const loki::Deseasonalizer::Result dsResult =
        loki::Deseasonalizer::run(filled, arimaCfg.deseasonalization);

    const std::vector<double>& residuals = dsResult.residuals;

    LOKI_INFO("Deseasonalization: strategy="
              + arimaCfg.deseasonalization.strategy
              + "  residuals n=" + std::to_string(residuals.size()));

    // Step 3: ARIMA analyze (differencing + order selection + fit + LjungBox)
    const loki::arima::ArimaResult arimaResult = m_analyzer.analyze(residuals);

    logResult(arimaResult);

    // Step 4: Forecast (optional)
    loki::arima::ForecastResult fcResult;
    if (arimaCfg.computeForecast && arimaCfg.forecastHorizon > 0.0) {
        const int horizon = forecastHorizonSamples(
            arimaCfg.forecastHorizon, filled);
        if (horizon >= 1) {
            loki::arima::ArimaForecaster forecaster(arimaResult);
            fcResult = forecaster.forecast(horizon);
            LOKI_INFO("Forecast: horizon=" + std::to_string(horizon)
                      + " steps");
        }
    }

    // Step 5: CSV
    try {
        writeCsv(cfg.csvDir, ts, filled,
                 arimaResult.residuals,
                 arimaResult.fitted,
                 fcResult.forecast,
                 fcResult.lower95,
                 fcResult.upper95);
    } catch (const loki::LOKIException& ex) {
        LOKI_ERROR(std::string("CSV export failed: ") + ex.what());
    }

    // Step 6: Protocol
    try {
        writeProtocol(cfg.protocolsDir, ts,
                      arimaResult, fcResult,
                      arimaCfg.deseasonalization.strategy);
    } catch (const loki::LOKIException& ex) {
        LOKI_ERROR(std::string("Protocol failed: ") + ex.what());
    }

    // Step 7: Plots
    try {
        // Generic plots on deseasonalized residuals via loki::Plot
        loki::Plot corePlot(cfg);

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
        if (cfg.plots.pacfPlot)   corePlot.pacf(resSeries);

        // ARIMA-specific plots (overlay, forecast, diagnostics panel)
        loki::arima::PlotArima arimaPlot(cfg);
        arimaPlot.plotAll(filled, residuals, arimaResult, fcResult, arimaCfg.forecastTail);

    } catch (const loki::LOKIException& ex) {
        LOKI_ERROR(std::string("Plotting failed: ") + ex.what());
    }
}

} // namespace loki::arima
