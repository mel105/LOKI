#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <loki/stationarity/adfTest.hpp>
#include <loki/stationarity/kpssTest.hpp>
#include <loki/stationarity/ppTest.hpp>
#include <loki/stationarity/stationarityResult.hpp>

#include <loki_test/synthetic.hpp>

#include <cmath>
#include <vector>

using namespace loki;
using namespace loki::stationarity;

namespace {

constexpr std::size_t N = 1000;

std::vector<double> stationarySeries()  { return loki::test::ar1(N, 0.3, 1.0); }
std::vector<double> unitRootSeries()    { return loki::test::randomWalk(N, 1.0); }

} // namespace

// ADF and PP: H0 = unit root. KPSS: H0 = stationary.

TEST_CASE("ADF rejects unit root for stationary AR(1)", "[stationarity][adf]")
{
    const auto r = AdfTest{}.test(stationarySeries());
    REQUIRE(r.rejected);
    REQUIRE(r.statistic < r.critVal1pct);
    REQUIRE(r.critVal1pct < r.critVal5pct);
    REQUIRE(r.critVal5pct < r.critVal10pct);
}

TEST_CASE("ADF does not reject unit root for random walk", "[stationarity][adf]")
{
    const auto r = AdfTest{}.test(unitRootSeries());
    REQUIRE_FALSE(r.rejected);
    REQUIRE(r.statistic > r.critVal5pct);
}

TEST_CASE("ADF with trend specification reports it", "[stationarity][adf]")
{
    AdfTest::Config cfg;
    cfg.trendType = "trend";
    const auto r = AdfTest(cfg).test(stationarySeries());
    REQUIRE(r.trendType == "trend");
    REQUIRE(r.rejected);
}

TEST_CASE("KPSS does not reject stationarity for AR(1)", "[stationarity][kpss]")
{
    const auto r = KpssTest{}.test(stationarySeries());
    REQUIRE_FALSE(r.rejected);
    REQUIRE(r.statistic < r.critVal5pct);
}

TEST_CASE("KPSS rejects stationarity for random walk", "[stationarity][kpss]")
{
    const auto r = KpssTest{}.test(unitRootSeries());
    REQUIRE(r.rejected);
    REQUIRE(r.statistic > r.critVal5pct);
}

TEST_CASE("PP rejects unit root for stationary AR(1)", "[stationarity][pp]")
{
    const auto r = PpTest{}.test(stationarySeries());
    REQUIRE(r.rejected);
}

TEST_CASE("PP does not reject unit root for random walk", "[stationarity][pp]")
{
    const auto r = PpTest{}.test(unitRootSeries());
    REQUIRE_FALSE(r.rejected);
}

TEST_CASE("Stationarity tests agree after differencing a random walk", "[stationarity]")
{
    const auto x = unitRootSeries();
    std::vector<double> dx(x.size() - 1);
    for (std::size_t t = 1; t < x.size(); ++t) {
        dx[t - 1] = x[t] - x[t - 1];
    }
    REQUIRE(AdfTest{}.test(dx).rejected);
    REQUIRE_FALSE(KpssTest{}.test(dx).rejected);
    REQUIRE(PpTest{}.test(dx).rejected);
}
