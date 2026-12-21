#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <loki/simulate/arimaSimulator.hpp>
#include <loki/simulate/kalmanSimulator.hpp>
#include <loki/arima/arimaFitter.hpp>
#include <loki/stats/descriptive.hpp>

#include <loki_test/synthetic.hpp>

#include <cmath>
#include <vector>

using namespace loki;
using namespace loki::simulate;
using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinRel;

TEST_CASE("ArimaSimulator: same seed gives the same series", "[simulate][arima]")
{
    ArimaSimulator::ParametricConfig cfg;
    cfg.seed = 7;
    const auto a = ArimaSimulator(cfg).generate(500);
    const auto b = ArimaSimulator(cfg).generate(500);
    REQUIRE(a.size() == 500);
    REQUIRE(a == b);
}

TEST_CASE("ArimaSimulator: batch realizations differ", "[simulate][arima]")
{
    ArimaSimulator::ParametricConfig cfg;
    const auto batch = ArimaSimulator(cfg).generateBatch(200, 3);
    REQUIRE(batch.size() == 3);
    REQUIRE(batch[0].size() == 200);
    REQUIRE(batch[0] != batch[1]);
    REQUIRE(batch[1] != batch[2]);
}

TEST_CASE("ArimaSimulator: series from a fitted model reproduces its AR coefficient", "[simulate][arima]")
{
    arima::ArimaFitter::Config fc;
    fc.order = {1, 0, 0};
    const arima::ArimaFitter fitter(fc);

    const auto model = fitter.fit(loki::test::ar1(5000, 0.6, 1.0));
    const auto y     = ArimaSimulator(model, 123).generate(6000);
    const auto refit = fitter.fit(y);

    REQUIRE_THAT(refit.arCoeffs[0], WithinAbs(model.arCoeffs[0], 0.04));
    REQUIRE_THAT(refit.sigma2,      WithinRel(model.sigma2, 0.08));
}

TEST_CASE("ArimaSimulator: d = 1 integrates the ARMA series", "[simulate][arima]")
{
    ArimaSimulator::ParametricConfig cfg;
    cfg.p = 0;
    cfg.d = 1;
    cfg.sigma = 0.5;
    const auto y = ArimaSimulator(cfg).generate(4000);
    std::vector<double> dy(y.size() - 1);
    for (std::size_t i = 1; i < y.size(); ++i) {
        dy[i - 1] = y[i] - y[i - 1];
    }
    REQUIRE_THAT(stats::stddev(dy), WithinRel(0.5, 0.05));
}

TEST_CASE("KalmanSimulator: local level increments have variance Q + 2R", "[simulate][kalman]")
{
    KalmanSimulator::Config cfg;
    cfg.model = "local_level";
    cfg.Q = 0.01;
    cfg.R = 0.04;
    const auto y = KalmanSimulator(cfg).generate(20000);
    REQUIRE(y.size() == 20000);
    std::vector<double> dy(y.size() - 1);
    for (std::size_t i = 1; i < y.size(); ++i) {
        dy[i - 1] = y[i] - y[i - 1];
    }
    // y[t] - y[t-1] = w[t] + v[t] - v[t-1]  ->  Var = Q + 2R
    const double sd = stats::stddev(dy);
    REQUIRE_THAT(sd * sd, WithinRel(cfg.Q + 2.0 * cfg.R, 0.05));
}

TEST_CASE("KalmanSimulator: same seed gives the same series", "[simulate][kalman]")
{
    KalmanSimulator::Config cfg;
    cfg.seed = 99;
    REQUIRE(KalmanSimulator(cfg).generate(300) == KalmanSimulator(cfg).generate(300));
}
