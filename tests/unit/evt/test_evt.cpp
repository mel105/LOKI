#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <loki/evt/gev.hpp>
#include <loki/evt/gpd.hpp>
#include <loki/evt/evtResult.hpp>
#include <loki/evt/thresholdSelector.hpp>
#include <loki/core/exceptions.hpp>

#include <loki_test/synthetic.hpp>

#include <algorithm>
#include <cmath>
#include <vector>

using namespace loki;
using namespace loki::evt;
using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinRel;

namespace {

std::vector<double> gpdSample(std::size_t n, double xi, double sigma, std::uint32_t seed)
{
    auto u = loki::test::uniform01(n, seed);
    for (auto& v : u) {
        v = Gpd::quantile(v, xi, sigma);
    }
    return u;
}

std::vector<double> gevSample(std::size_t n, double xi, double sigma, double mu,
                              std::uint32_t seed)
{
    auto u = loki::test::uniform01(n, seed);
    for (auto& v : u) {
        v = Gev::quantile(v, xi, sigma, mu);
    }
    return u;
}

} // namespace

TEST_CASE("Gpd: quantile inverts cdf", "[evt][gpd]")
{
    for (double xi : {-0.3, 0.0, 0.25}) {
        for (double p : {0.01, 0.5, 0.9, 0.999}) {
            const double x = Gpd::quantile(p, xi, 2.0);
            REQUIRE_THAT(Gpd::cdf(x, xi, 2.0), WithinAbs(p, 1.0e-12));
        }
    }
}

TEST_CASE("Gpd: xi = 0 is the exponential distribution", "[evt][gpd]")
{
    REQUIRE_THAT(Gpd::cdf(1.5, 0.0, 1.0), WithinAbs(1.0 - std::exp(-1.5), 1.0e-12));
    REQUIRE_THAT(Gpd::quantile(0.5, 0.0, 3.0), WithinAbs(3.0 * std::log(2.0), 1.0e-12));
}

TEST_CASE("Gpd::fit recovers shape and scale", "[evt][gpd]")
{
    constexpr double XI = 0.2;
    constexpr double SIGMA = 1.5;
    const auto exc = gpdSample(5000, XI, SIGMA, 11U);
    const auto r = Gpd::fit(exc, 10.0);
    REQUIRE(r.nExceedances == 5000);
    REQUIRE_THAT(r.threshold, WithinAbs(10.0, 1.0e-12));
    REQUIRE_THAT(r.xi,    WithinAbs(XI, 0.05));
    REQUIRE_THAT(r.sigma, WithinRel(SIGMA, 0.05));
}

TEST_CASE("Gpd::fit: empty input throws DataException", "[evt][gpd]")
{
    REQUIRE_THROWS_AS(Gpd::fit({}, 0.0), DataException);
}

TEST_CASE("Gpd::returnLevel grows with return period", "[evt][gpd]")
{
    const double r10  = Gpd::returnLevel(10.0,  5.0, 2.0, 0.1, 1.0);
    const double r100 = Gpd::returnLevel(100.0, 5.0, 2.0, 0.1, 1.0);
    REQUIRE(r10 > 2.0);
    REQUIRE(r100 > r10);
    // lambda * T exceedances -> exceedance probability 1/(lambda*T).
    REQUIRE_THAT(r100, WithinAbs(2.0 + Gpd::quantile(1.0 - 1.0 / 500.0, 0.1, 1.0), 1.0e-12));
}

TEST_CASE("Gev: quantile inverts cdf", "[evt][gev]")
{
    for (double xi : {-0.2, 0.0, 0.3}) {
        for (double p : {0.05, 0.5, 0.95}) {
            const double x = Gev::quantile(p, xi, 1.2, 5.0);
            REQUIRE_THAT(Gev::cdf(x, xi, 1.2, 5.0), WithinAbs(p, 1.0e-12));
        }
    }
}

TEST_CASE("Gev: xi = 0 is the Gumbel distribution", "[evt][gev]")
{
    // Gumbel median = mu - sigma * ln(ln 2)
    REQUIRE_THAT(Gev::quantile(0.5, 0.0, 2.0, 10.0),
                 WithinAbs(10.0 - 2.0 * std::log(std::log(2.0)), 1.0e-12));
}

TEST_CASE("Gev::fit recovers parameters", "[evt][gev]")
{
    constexpr double XI = 0.1, SIGMA = 2.0, MU = 30.0;
    const auto maxima = gevSample(3000, XI, SIGMA, MU, 5U);
    const auto r = Gev::fit(maxima);
    REQUIRE(r.nBlockMaxima == 3000);
    REQUIRE_THAT(r.mu,    WithinAbs(MU, 0.15));
    REQUIRE_THAT(r.sigma, WithinRel(SIGMA, 0.06));
    REQUIRE_THAT(r.xi,    WithinAbs(XI, 0.05));
}

TEST_CASE("Gev::fit: fewer than 3 maxima throws DataException", "[evt][gev]")
{
    REQUIRE_THROWS_AS(Gev::fit({1.0, 2.0}), DataException);
}

TEST_CASE("Gev::returnLevel is the (1 - 1/T) quantile", "[evt][gev]")
{
    REQUIRE_THAT(Gev::returnLevel(100.0, 0.1, 2.0, 30.0),
                 WithinAbs(Gev::quantile(0.99, 0.1, 2.0, 30.0), 1.0e-9));
}

TEST_CASE("ThresholdSelector::manual keeps the given threshold", "[evt][threshold]")
{
    const auto data = gpdSample(2000, 0.1, 1.0, 3U);
    const auto r = ThresholdSelector::manual(data, 1.0);
    REQUIRE_THAT(r.selected, WithinAbs(1.0, 1.0e-12));
}

TEST_CASE("ThresholdSelector::autoSelect returns a value inside the data range", "[evt][threshold]")
{
    const auto data = gpdSample(3000, 0.1, 1.0, 4U);
    const auto r = ThresholdSelector::autoSelect(data);
    REQUIRE_FALSE(r.candidates.empty());
    REQUIRE(r.candidates.size() == r.meanExcess.size());
    REQUIRE(r.selected >= *std::min_element(data.begin(), data.end()));
    REQUIRE(r.selected <  *std::max_element(data.begin(), data.end()));
}
