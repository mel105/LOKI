#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <loki/qc/qcAnalyzer.hpp>
#include <loki/qc/qcFlags.hpp>
#include <loki/qc/qcResult.hpp>
#include <loki/qc/qcConfig.hpp>

#include <loki_test/synthetic.hpp>

#include <filesystem>
#include <string>
#include <vector>

using namespace loki;
using namespace loki::qc;
using Catch::Matchers::WithinAbs;

namespace {

constexpr std::size_t N = 2000;
constexpr double STEP_DAYS = 1.0 / 24.0;   // hourly
constexpr std::size_t GAP_START = 500;
constexpr std::size_t GAP_LEN   = 48;     // two days missing

// Hourly series with one 2-day gap and two gross outliers.
TimeSeries makeQcSeries()
{
    const auto noise = loki::test::whiteNoise(N, 1.0);
    SeriesMetadata meta;
    meta.stationId     = "TEST";
    meta.componentName = "value";
    TimeSeries ts(meta);
    for (std::size_t i = 0; i < N; ++i) {
        if (i >= GAP_START && i < GAP_START + GAP_LEN) {
            continue;
        }
        double v = 10.0 + noise[i];
        if (i == 100)  v += 50.0;
        if (i == 1500) v -= 50.0;
        ts.append(::TimeStamp::fromMjd(loki::test::BASE_MJD + static_cast<double>(i) * STEP_DAYS), v);
    }
    return ts;
}

QcAppConfig qcConfig(const std::string& tag)
{
    // One directory per test case: CTest runs test cases in parallel.
    const auto root = std::filesystem::temp_directory_path() / ("loki_test_qc_" + tag);
    QcAppConfig cfg;
    // Outliers are searched in residuals from a centred MA; the first and
    // last maWindowSize/2 epochs are not checked, so keep the window short.
    cfg.qc.maWindowSize = 25;
    // No plots: gnuplot may be missing on the test machine (SIGPIPE).
    cfg.qcPlots.qcCoverage  = false;
    cfg.qcPlots.qcHistogram = false;
    cfg.qcPlots.qcAcf       = false;
    cfg.workspace    = root;
    cfg.protocolsDir = root / "PROTOCOLS";
    cfg.csvDir       = root / "CSV";
    cfg.imgDir       = root / "IMG";
    cfg.logDir       = root / "LOG";
    for (const auto& d : {cfg.protocolsDir, cfg.csvDir, cfg.imgDir, cfg.logDir}) {
        std::filesystem::create_directories(d);
    }
    return cfg;
}

} // namespace

TEST_CASE("QcAnalyzer: sampling, gap and coverage", "[qc]")
{
    const auto ts = makeQcSeries();
    const auto r = QcAnalyzer(qcConfig("sampling")).run(ts, "synthetic");

    REQUIRE(r.nEpochs == N - GAP_LEN);
    REQUIRE_THAT(r.medianStepSeconds, WithinAbs(3600.0, 1.0e-3));
    REQUIRE(r.nGaps == 1);
    REQUIRE(r.completenessFraction < 1.0);
    REQUIRE(r.completenessFraction > 0.95);
    REQUIRE(r.longestGapDays > 1.9);
    REQUIRE(r.longestGapDays < 2.1);
}

TEST_CASE("QcAnalyzer: descriptive statistics", "[qc]")
{
    const auto r = QcAnalyzer(qcConfig("stats")).run(makeQcSeries(), "synthetic");
    REQUIRE(r.nNan == 0);
    REQUIRE(r.nValid == N - GAP_LEN);
    REQUIRE_THAT(r.median, WithinAbs(10.0, 0.1));
    REQUIRE(r.minVal < -30.0);
    REQUIRE(r.maxVal > 50.0);
    REQUIRE(r.p05 < r.p25);
    REQUIRE(r.p25 < r.p75);
    REQUIRE(r.p75 < r.p95);
}

TEST_CASE("QcAnalyzer: gross outliers are flagged", "[qc]")
{
    const auto ts = makeQcSeries();
    const auto r = QcAnalyzer(qcConfig("outliers")).run(ts, "synthetic");
    REQUIRE(r.nOutliersTotal >= 2);
    REQUIRE(r.flags.size() == ts.size());
    // Outlier epochs: index 100 and 1500 - GAP_LEN in the stored series.
    REQUIRE((r.flags[100] & (FLAG_OUTLIER_IQR | FLAG_OUTLIER_MAD | FLAG_OUTLIER_ZSC)) != 0);
    REQUIRE((r.flags[1500 - GAP_LEN] & (FLAG_OUTLIER_IQR | FLAG_OUTLIER_MAD | FLAG_OUTLIER_ZSC)) != 0);
    REQUIRE(r.flags[0] == FLAG_VALID);
}
