#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <loki/arima/arimaFitter.hpp>
#include <loki/arima/arimaForecaster.hpp>
#include <loki/arima/arimaResult.hpp>
#include <loki/core/exceptions.hpp>

#include <loki_test/synthetic.hpp>

#include <cmath>
#include <vector>

using namespace loki;
using namespace loki::arima;
using Catch::Matchers::WithinAbs;

namespace {

ArimaFitter makeFitter(int p, int d, int q)
{
    ArimaFitter::Config cfg;
    cfg.order = ArimaOrder{p, d, q};
    return ArimaFitter(cfg);
}

} // namespace

TEST_CASE("ArimaFitter::arLags / maLags with seasonal part", "[arima]")
{
    REQUIRE(ArimaFitter::arLags(2, 0, 0)  == std::vector<int>{1, 2});
    REQUIRE(ArimaFitter::arLags(1, 1, 12) == std::vector<int>{1, 12, 13});
    REQUIRE(ArimaFitter::maLags(0, 1, 4)  == std::vector<int>{4});
}

TEST_CASE("ArimaFitter: AR(1) coefficient is recovered", "[arima]")
{
    constexpr double PHI   = 0.7;
    constexpr double SIGMA = 1.0;
    const auto y = loki::test::ar1(5000, PHI, SIGMA);

    const auto r = makeFitter(1, 0, 0).fit(y);
    REQUIRE(r.arCoeffs.size() == 1);
    REQUIRE(r.maCoeffs.empty());
    REQUIRE_THAT(r.arCoeffs[0], WithinAbs(PHI, 0.03));
    REQUIRE_THAT(r.sigma2, WithinAbs(SIGMA * SIGMA, 0.1));
    REQUIRE_THAT(r.intercept, WithinAbs(0.0, 0.1));
    REQUIRE(r.method == "css");
}

TEST_CASE("ArimaFitter: ARIMA(1,1,0) on integrated AR(1)", "[arima]")
{
    constexpr double PHI = 0.5;
    auto x = loki::test::ar1(4000, PHI, 1.0);
    for (std::size_t t = 1; t < x.size(); ++t) {
        x[t] += x[t - 1];   // integrate once
    }
    const auto r = makeFitter(1, 1, 0).fit(x);
    REQUIRE(r.arCoeffs.size() == 1);
    REQUIRE_THAT(r.arCoeffs[0], WithinAbs(PHI, 0.05));
}

TEST_CASE("ArimaFitter: MA(1) coefficient sign and size", "[arima]")
{
    constexpr double THETA = 0.6;
    const auto e = loki::test::whiteNoise(6000, 1.0);
    std::vector<double> y(e.size());
    y[0] = e[0];
    for (std::size_t t = 1; t < y.size(); ++t) {
        y[t] = e[t] + THETA * e[t - 1];
    }
    const auto r = makeFitter(0, 0, 1).fit(y);
    REQUIRE(r.maCoeffs.size() == 1);
    REQUIRE_THAT(r.maCoeffs[0], WithinAbs(THETA, 0.1));
}

TEST_CASE("ArimaFitter: larger model has no worse log-likelihood", "[arima]")
{
    const auto y = loki::test::ar1(2000, 0.6, 1.0);
    const auto r1 = makeFitter(1, 0, 0).fit(y);
    const auto r3 = makeFitter(3, 0, 0).fit(y);
    REQUIRE(std::isfinite(r1.aic));
    REQUIRE(std::isfinite(r1.bic));
    // BIC penalises the two useless lags.
    REQUIRE(r1.bic < r3.bic);
}

TEST_CASE("ArimaFitter: too short series throws SeriesTooShortException", "[arima]")
{
    REQUIRE_THROWS_AS(makeFitter(1, 0, 0).fit({}), SeriesTooShortException);
    REQUIRE_THROWS_AS(makeFitter(1, 0, 0).fit({1.0, 2.0, 3.0, 4.0, 5.0}),
                      SeriesTooShortException);
}

TEST_CASE("ArimaForecaster: AR(1) forecast decays toward the mean", "[arima][forecast]")
{
    const auto y = loki::test::ar1(3000, 0.8, 1.0);
    const auto fit = makeFitter(1, 0, 0).fit(y);
    const auto fc  = ArimaForecaster(fit).forecast(50);

    REQUIRE(fc.horizon == 50);
    REQUIRE(fc.forecast.size() == 50);
    REQUIRE(fc.lower95.size()  == 50);
    REQUIRE(fc.upper95.size()  == 50);

    const double mean = fit.intercept / (1.0 - fit.arCoeffs[0]);
    REQUIRE_THAT(fc.forecast.back(), WithinAbs(mean, 0.05));

    for (std::size_t h = 0; h < fc.forecast.size(); ++h) {
        REQUIRE(fc.lower95[h] < fc.forecast[h]);
        REQUIRE(fc.upper95[h] > fc.forecast[h]);
        if (h > 0) {
            // Prediction interval widens with the horizon.
            REQUIRE(fc.upper95[h] - fc.lower95[h]
                    >= fc.upper95[h - 1] - fc.lower95[h - 1] - 1.0e-12);
        }
    }
}
