#include <loki/ssa/ssaPipeline.hpp>

#include <loki/core/exceptions.hpp>
#include <loki/core/logger.hpp>
#include <loki/io/csvTable.hpp>
#include <loki/ssa/plotSsa.hpp>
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

namespace loki::ssa {

namespace {

// ----------------------------------------------------------------------------
//  CSV export
//  Columns: mjd;original;trend;noise;[per-group...]
// ----------------------------------------------------------------------------

void writeCsv(const std::filesystem::path&   csvDir,
                     const loki::TimeSeries&         ts,
                     const loki::ssa::SsaResult&     result)
{
    const auto& m    = ts.metadata();
    std::string base = m.stationId;
    if (!m.componentName.empty()) {
        if (!base.empty()) base += "_";
        base += m.componentName;
    }
    if (base.empty()) base = "series";

    const std::filesystem::path outPath = csvDir / (base + "_ssa.csv");
    std::ofstream csv(outPath);
    if (!csv.is_open()) {
        LOKI_WARNING("writeCsv: cannot open: " + outPath.string());
        return;
    }

    // Collect extra groups (not trend, not noise) in order
    std::vector<const loki::ssa::SsaGroup*> extraGroups;
    for (const auto& g : result.groups) {
        if (g.name != "trend" && g.name != "noise") {
            extraGroups.push_back(&g);
        }
    }

    // Header
    csv << "mjd;original;trend;noise";
    for (const auto* g : extraGroups) csv << ";" << g->name;
    csv << "\n";

    csv << std::fixed << std::setprecision(10);

    constexpr double NaN = std::numeric_limits<double>::quiet_NaN();
    const std::size_t n = ts.size();

    auto safeVal = [&](const std::vector<double>& v, std::size_t k) -> double {
        return (k < v.size()) ? v[k] : NaN;
    };

    for (std::size_t i = 0; i < n; ++i) {
        csv << ts[i].time.mjd() << ";"
            << ts[i].value << ";"
            << safeVal(result.trend, i) << ";"
            << safeVal(result.noise, i);
        for (const auto* g : extraGroups) {
            csv << ";" << safeVal(g->reconstruction, i);
        }
        csv << "\n";
    }

    LOKI_INFO("CSV written: " + outPath.string());
}

// ----------------------------------------------------------------------------
//  CSV export of the decomposition itself, for the plots
//  Columns: mjd, F1.. (first components), component, eigenvalue, variance,
//           group, w1.. (w-correlation matrix), window
// ----------------------------------------------------------------------------

void writeComponentsCsv(const std::filesystem::path& csvDir,
                        const loki::TimeSeries&      ts,
                        const SsaResult&             result)
{
    constexpr std::size_t MAX_COMPONENTS = 8;

    const auto& m    = ts.metadata();
    std::string base = m.stationId;
    if (!m.componentName.empty()) {
        if (!base.empty()) base += "_";
        base += m.componentName;
    }
    if (base.empty()) base = "series";

    std::vector<double> mjd, index;
    for (std::size_t i = 0; i < ts.size(); ++i) mjd.push_back(ts[i].time.mjd());

    std::vector<std::string> group(result.eigenvalues.size());
    for (const SsaGroup& g : result.groups) {
        for (const int k : g.indices) {
            if (k >= 0 && static_cast<std::size_t>(k) < group.size()) {
                group[static_cast<std::size_t>(k)] = g.name;
            }
        }
    }
    for (std::size_t k = 0; k < result.eigenvalues.size(); ++k) {
        index.push_back(static_cast<double>(k + 1));
    }

    loki::io::CsvTable table;
    table.add("mjd", mjd);
    for (std::size_t k = 0; k < std::min(MAX_COMPONENTS, result.components.size()); ++k) {
        table.add("F" + std::to_string(k + 1), result.components[k]);
    }
    table.add("component", index);
    table.add("eigenvalue", result.eigenvalues);
    table.add("variance", result.varianceFractions);
    table.addText("group", group);
    for (std::size_t k = 0; k < result.wCorrMatrix.size(); ++k) {
        table.add("w" + std::to_string(k + 1), result.wCorrMatrix[k]);
    }
    table.add("window", static_cast<double>(result.L));
    table.write(csvDir / (base + "_ssa_components.csv"));
}

// ----------------------------------------------------------------------------
//  Protocol
// ----------------------------------------------------------------------------

void writeProtocol(const std::filesystem::path& protDir,
                           const loki::TimeSeries&       ts,
                           const loki::ssa::SsaResult&   result)
{
    std::filesystem::create_directories(protDir);

    const auto& m    = ts.metadata();
    std::string base = m.stationId;
    if (!m.componentName.empty()) {
        if (!base.empty()) base += "_";
        base += m.componentName;
    }
    if (base.empty()) base = "series";

    const std::filesystem::path outPath = protDir / (base + "_ssa.txt");
    std::ofstream prot(outPath);
    if (!prot.is_open()) {
        LOKI_WARNING("writeProtocol: cannot open: " + outPath.string());
        return;
    }

    auto line = [&](const std::string& s) { prot << s << "\n"; };
    auto fmtD = [](double v) {
        std::ostringstream oss;
        oss << std::fixed << std::setprecision(6) << v;
        return oss.str();
    };

    line("============================================================");
    line("LOKI SSA PROTOCOL");
    line("============================================================");
    line("Series  : " + base);
    line("n       : " + std::to_string(result.n));
    line("L       : " + std::to_string(result.L));
    line("K       : " + std::to_string(result.K));
    line("Method  : " + result.groupingMethod);
    line("");

    line("--- EIGENVALUES (first 20) ---");
    const int nEig = std::min(static_cast<int>(result.eigenvalues.size()), 20);
    double cumVar = 0.0;
    for (int i = 0; i < nEig; ++i) {
        cumVar += result.varianceFractions[static_cast<std::size_t>(i)];
        std::ostringstream oss;
        oss << "  [" << std::setw(3) << i << "]"
            << "  eigenvalue=" << fmtD(result.eigenvalues[static_cast<std::size_t>(i)])
            << "  varFrac=" << fmtD(result.varianceFractions[static_cast<std::size_t>(i)])
            << "  cumul=" << fmtD(cumVar);
        line(oss.str());
    }
    line("");

    line("--- GROUPS ---");
    for (const auto& g : result.groups) {
        std::ostringstream oss;
        oss << "  " << g.name
            << "  varFrac=" << fmtD(g.varianceFraction)
            << "  indices=[";
        for (std::size_t j = 0; j < g.indices.size(); ++j) {
            if (j > 0) oss << ",";
            oss << g.indices[j];
        }
        oss << "]";
        line(oss.str());
    }
    line("");
    line("============================================================");

    LOKI_INFO("Protocol written: " + outPath.string());
}

// ----------------------------------------------------------------------------
//  Log result summary
// ----------------------------------------------------------------------------

void logResult(const loki::ssa::SsaResult& result)
{
    LOKI_INFO("SSA result: n=" + std::to_string(result.n)
              + "  L=" + std::to_string(result.L)
              + "  K=" + std::to_string(result.K)
              + "  r=" + std::to_string(result.eigenvalues.size())
              + "  groups=" + std::to_string(result.groups.size())
              + "  method=" + result.groupingMethod);

    double cumVar = 0.0;
    for (std::size_t i = 0;
         i < std::min(result.varianceFractions.size(), std::size_t{10});
         ++i)
    {
        cumVar += result.varianceFractions[i];
    }
    LOKI_INFO("  cumulative variance (first 10 eigentriples): "
              + std::to_string(cumVar * 100.0) + "%");
}

} // namespace

// ----------------------------------------------------------------------------
//  SsaPipeline
// ----------------------------------------------------------------------------

SsaPipeline::SsaPipeline(const SsaAppConfig& cfg)
    : m_cfg{cfg}
    , m_analyzer{cfg}
{
}

void SsaPipeline::run(const TimeSeries& ts) const
{
    const auto& cfg = m_cfg;
    const SsaConfig& ssaCfg = cfg.ssa;
    const std::string name =
        ts.metadata().stationId.empty()
        ? ts.metadata().componentName
        : ts.metadata().stationId + "_" + ts.metadata().componentName;

    LOKI_INFO("--- Processing series: " + name
              + "  n=" + std::to_string(ts.size()) + " ---");

    // Step 1: Gap filling
    loki::GapFiller::Config gfCfg;
    {
        const std::string& s = ssaCfg.gapFillStrategy;
        if      (s == "forward_fill") gfCfg.strategy = loki::GapFiller::Strategy::FORWARD_FILL;
        else if (s == "mean")         gfCfg.strategy = loki::GapFiller::Strategy::MEAN;
        else if (s == "spline")       gfCfg.strategy = loki::GapFiller::Strategy::SPLINE;
        else if (s == "none")         gfCfg.strategy = loki::GapFiller::Strategy::NONE;
        else                          gfCfg.strategy = loki::GapFiller::Strategy::LINEAR;
    }
    gfCfg.maxFillLength = static_cast<std::size_t>(
        std::max(0, ssaCfg.gapFillMaxLength));
    loki::GapFiller gapFiller(gfCfg);
    const loki::TimeSeries filled = gapFiller.fill(ts);

    // Step 2: Deseasonalize (usually "none" for SSA)
    const loki::Deseasonalizer::Result dsResult =
        loki::Deseasonalizer::run(filled, ssaCfg.deseasonalization);
    const std::vector<double>& values = dsResult.residuals;

    LOKI_INFO("Deseasonalization: strategy="
              + ssaCfg.deseasonalization.strategy
              + "  n=" + std::to_string(values.size()));

    // Step 3: SSA analysis
    const loki::ssa::SsaResult ssaResult = m_analyzer.analyze(values);
    logResult(ssaResult);

    // Step 4: CSV
    try {
        std::filesystem::create_directories(cfg.csvDir);
        writeCsv(cfg.csvDir, filled, ssaResult);
        writeComponentsCsv(cfg.csvDir, filled, ssaResult);
    } catch (const loki::LOKIException& ex) {
        LOKI_ERROR(std::string("CSV export failed: ") + ex.what());
    }

    // Step 5: Protocol
    try {
        writeProtocol(cfg.protocolsDir, filled, ssaResult);
    } catch (const loki::LOKIException& ex) {
        LOKI_ERROR(std::string("Protocol failed: ") + ex.what());
    }

    // Step 6: Plots
    try {
        std::filesystem::create_directories(cfg.imgDir);
        loki::ssa::PlotSsa ssaPlot(cfg);
        ssaPlot.plotAll(filled, ssaResult);
    } catch (const loki::LOKIException& ex) {
        LOKI_ERROR(std::string("Plotting failed: ") + ex.what());
    }
}

} // namespace loki::ssa
