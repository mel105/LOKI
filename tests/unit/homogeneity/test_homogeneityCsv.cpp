#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <loki/homogeneity/homogeneityAnalyzer.hpp>
#include <loki/homogeneity/homogeneityConfig.hpp>

#include <loki_test/synthetic.hpp>

#include <cmath>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

using namespace loki;
using Catch::Matchers::WithinAbs;

namespace {

constexpr std::size_t N         = 400;
constexpr std::size_t GAP_START = 100;
constexpr std::size_t GAP_LEN   = 5;

HomogeneityAppConfig csvConfig()
{
    const auto root = std::filesystem::temp_directory_path() / "loki_test_homogeneity_csv";
    HomogeneityAppConfig cfg;
    cfg.workspace    = root;
    cfg.protocolsDir = root / "PROTOCOLS";
    cfg.csvDir       = root / "CSV";
    cfg.imgDir       = root / "IMG";

    // Only gap filling changes the series, so every column is predictable.
    cfg.homogeneity.preOutlier.enabled         = false;
    cfg.homogeneity.postOutlier.enabled        = false;
    cfg.homogeneity.deseasonalization.strategy = "none";
    cfg.homogeneity.applyAdjustment            = false;

    // No plots: gnuplot may be missing on the test machine (SIGPIPE).
    auto& p = cfg.plots;
    p.timeSeries = p.comparison = p.histogram = p.acf = p.qqPlot = p.boxplot = false;
    auto& op = cfg.outlierPlots;
    op.originalSeries = op.adjustedSeries = op.homogComparison = op.deseasonalized = false;
    op.seasonalOverlay = op.residualsWithBounds = op.outlierOverlay = false;
    auto& hp = cfg.homogeneityPlots;
    hp.changePoints = hp.shiftMagnitudes = hp.correctionCurve = false;
    return cfg;
}

} // namespace

TEST_CASE("Homogeneity CSV keeps columns aligned when gap filling inserts epochs",
          "[homogeneity][csv]")
{
    const auto values = loki::test::whiteNoise(N, 1.0);
    const auto full   = loki::test::makeSeries(values);
    TimeSeries ts(full.metadata());
    for (std::size_t i = 0; i < N; ++i) {
        if (i < GAP_START || i >= GAP_START + GAP_LEN) {
            ts.append(full[i].time, full[i].value);
        }
    }

    const HomogeneityAppConfig cfg = csvConfig();
    homogeneity::HomogeneityAnalyzer(cfg).run(ts, "GAP");

    std::ifstream in(cfg.csvDir / "homogeneity_GAP_value.csv");
    REQUIRE(in.is_open());
    std::string line;
    std::getline(in, line);
    REQUIRE(line == "mjd;original;seasonal;deseasonalized;adjusted;flag;change_point");

    std::size_t i = 0;
    for (; std::getline(in, line); ++i) {
        std::vector<std::string> cells;
        std::istringstream row(line);
        for (std::string cell; std::getline(row, cell, ';');) {
            cells.push_back(cell);
        }
        REQUIRE(cells.size() == 7);
        REQUIRE(i < N);
        CHECK_THAT(std::stod(cells[0]), WithinAbs(full[i].time.mjd(), 1e-6));
        if (i >= GAP_START && i < GAP_START + GAP_LEN) {
            CHECK(cells[1].find("nan") != std::string::npos);
            CHECK(std::isfinite(std::stod(cells[4])));
        } else {
            CHECK_THAT(std::stod(cells[1]), WithinAbs(values[i], 1e-9));
            CHECK_THAT(std::stod(cells[4]), WithinAbs(values[i], 1e-9));
        }
    }
    CHECK(i == N);
}
