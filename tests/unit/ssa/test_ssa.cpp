#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <loki/ssa/ssaAnalyzer.hpp>
#include <loki/ssa/ssaResult.hpp>
#include <loki/ssa/ssaConfig.hpp>
#include <loki/core/exceptions.hpp>

#include <loki_test/synthetic.hpp>

#include <cmath>
#include <numeric>
#include <vector>

using namespace loki;
using namespace loki::ssa;
using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinRel;

namespace {

constexpr std::size_t N = 400;
constexpr int L = 48;   // multiple of the period below

std::vector<double> trendPlusSine()
{
    std::vector<double> y = loki::test::sine(N, 1.0, 12.0, 2.0);
    for (std::size_t i = 0; i < N; ++i) {
        y[i] += 0.01 * static_cast<double>(i);
    }
    return y;
}

SsaAppConfig ssaConfig(int svdRank)
{
    SsaAppConfig cfg;
    cfg.ssa.window.windowLength = L;
    cfg.ssa.svdRank             = svdRank;
    cfg.ssa.grouping.method     = "variance";
    cfg.ssa.computeWCorr        = true;
    cfg.ssa.wcorrMaxComponents  = 10;
    return cfg;
}

} // namespace

TEST_CASE("SsaAnalyzer: explicit window length is used", "[ssa]")
{
    const SsaAnalyzer a(ssaConfig(0));
    REQUIRE(a.resolveWindowLength(N) == L);
    const auto r = a.analyze(trendPlusSine());
    REQUIRE(r.n == N);
    REQUIRE(r.L == L);
    REQUIRE(r.K == static_cast<int>(N) - L + 1);
}

TEST_CASE("SsaAnalyzer: full decomposition reconstructs the series", "[ssa]")
{
    const auto y = trendPlusSine();
    const auto r = SsaAnalyzer(ssaConfig(0)).analyze(y);
    REQUIRE(r.components.size() == static_cast<std::size_t>(L));

    for (std::size_t t = 0; t < N; ++t) {
        double sum = 0.0;
        for (const auto& c : r.components) {
            sum += c[t];
        }
        REQUIRE_THAT(sum, WithinAbs(y[t], 1.0e-8));
    }
}

TEST_CASE("SsaAnalyzer: eigenvalues descending, fractions sum to 1", "[ssa]")
{
    const auto r = SsaAnalyzer(ssaConfig(0)).analyze(trendPlusSine());
    for (std::size_t i = 1; i < r.eigenvalues.size(); ++i) {
        REQUIRE(r.eigenvalues[i] <= r.eigenvalues[i - 1] + 1.0e-9);
    }
    const double total = std::accumulate(r.varianceFractions.begin(),
                                         r.varianceFractions.end(), 0.0);
    REQUIRE_THAT(total, WithinAbs(1.0, 1.0e-9));
}

TEST_CASE("SsaAnalyzer: a pure sinusoid gives one pair of equal eigenvalues", "[ssa]")
{
    const auto y = loki::test::sine(N, 1.0, 12.0, 1.0);
    const auto r = SsaAnalyzer(ssaConfig(0)).analyze(y);
    REQUIRE(r.eigenvalues.size() >= 3);
    REQUIRE_THAT(r.eigenvalues[1], WithinRel(r.eigenvalues[0], 0.05));
    REQUIRE(r.varianceFractions[0] + r.varianceFractions[1] > 0.999);
}

TEST_CASE("SsaAnalyzer: randomized SVD agrees with full decomposition", "[ssa]")
{
    const auto y = trendPlusSine();
    const auto full = SsaAnalyzer(ssaConfig(0)).analyze(y);
    const auto fast = SsaAnalyzer(ssaConfig(10)).analyze(y);
    REQUIRE(fast.eigenvalues.size() == 10);
    for (std::size_t i = 0; i < 3; ++i) {
        REQUIRE_THAT(fast.eigenvalues[i], WithinRel(full.eigenvalues[i], 1.0e-6));
    }
}

TEST_CASE("SsaAnalyzer: w-correlation matrix is symmetric with unit diagonal", "[ssa]")
{
    const auto r = SsaAnalyzer(ssaConfig(0)).analyze(trendPlusSine());
    REQUIRE_FALSE(r.wCorrMatrix.empty());
    const std::size_t m = r.wCorrMatrix.size();
    for (std::size_t i = 0; i < m; ++i) {
        REQUIRE_THAT(r.wCorrMatrix[i][i], WithinAbs(1.0, 1.0e-9));
        for (std::size_t j = 0; j < m; ++j) {
            REQUIRE_THAT(r.wCorrMatrix[i][j], WithinAbs(r.wCorrMatrix[j][i], 1.0e-12));
        }
    }
}

TEST_CASE("SsaAnalyzer: manual grouping reconstructs named groups", "[ssa]")
{
    SsaAppConfig cfg = ssaConfig(0);
    cfg.ssa.grouping.method       = "manual";
    cfg.ssa.grouping.manualGroups = {{"trend", {0}}, {"annual", {1, 2}}};
    const auto y = trendPlusSine();
    const auto r = SsaAnalyzer(cfg).analyze(y);
    REQUIRE(r.groupingMethod == "manual");
    REQUIRE(r.trend.size() == N);
    bool found = false;
    for (const auto& g : r.groups) {
        if (g.name == "annual") {
            found = true;
            REQUIRE(g.indices == std::vector<int>{1, 2});
            REQUIRE(g.reconstruction.size() == N);
        }
    }
    REQUIRE(found);
}

TEST_CASE("SsaAnalyzer: too short series throws", "[ssa]")
{
    REQUIRE_THROWS_AS(SsaAnalyzer(ssaConfig(0)).analyze({1.0, 2.0}), SeriesTooShortException);
}
