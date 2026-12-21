#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <loki/kalman/kalmanFilter.hpp>
#include <loki/kalman/kalmanModelBuilder.hpp>
#include <loki/kalman/rtsSmoother.hpp>
#include <loki/core/exceptions.hpp>

#include <loki_test/synthetic.hpp>

#include <cmath>
#include <limits>
#include <vector>

using namespace loki;
using namespace loki::kalman;
using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinRel;

namespace {

// Steady-state Kalman gain of the local level model.
// Riccati: Pp^2 - q*Pp - q*r = 0 -> Pp = (q + sqrt(q^2 + 4qr)) / 2, K = Pp / (Pp + r).
double steadyStateGain(double q, double r)
{
    const double pp = 0.5 * (q + std::sqrt(q * q + 4.0 * q * r));
    return pp / (pp + r);
}

} // namespace

TEST_CASE("KalmanModelBuilder: non-positive noise throws ConfigException", "[kalman]")
{
    REQUIRE_THROWS_AS(KalmanModelBuilder::localLevel(0.0, 1.0), ConfigException);
    REQUIRE_THROWS_AS(KalmanModelBuilder::localLevel(1.0, -1.0), ConfigException);
    REQUIRE_THROWS_AS(KalmanModelBuilder::localTrend(0.0, 1.0, 1.0), ConfigException);
}

TEST_CASE("KalmanModelBuilder: model dimensions", "[kalman]")
{
    const auto ll = KalmanModelBuilder::localLevel(1.0e-4, 4.0e-4);
    REQUIRE(ll.F.rows() == 1);
    REQUIRE(ll.H.cols() == 1);

    const auto lt = KalmanModelBuilder::localTrend(1.0, 1.0e-4, 4.0e-4);
    REQUIRE(lt.F.rows() == 2);
    REQUIRE(lt.F.cols() == 2);
    REQUIRE(lt.H.cols() == 2);
    REQUIRE(lt.x0.size() == 2);
}

TEST_CASE("KalmanFilter: empty input throws DataException", "[kalman]")
{
    const KalmanFilter kf(KalmanModelBuilder::localLevel(1.0, 1.0));
    REQUIRE_THROWS_AS(kf.run({}), DataException);
}

TEST_CASE("KalmanFilter: local level gain converges to Riccati steady state", "[kalman]")
{
    const double q = 1.0e-4;
    const double r = 4.0e-6;
    const KalmanFilter kf(KalmanModelBuilder::localLevel(q, r));
    const auto steps = kf.run(std::vector<double>(200, 1.0));
    REQUIRE(steps.size() == 200);
    REQUIRE_THAT(steps.back().kalmanGain0, WithinRel(steadyStateGain(q, r), 1.0e-6));
}

TEST_CASE("KalmanFilter: constant signal plus noise is recovered", "[kalman]")
{
    constexpr double LEVEL = 5.0;
    constexpr double SIGMA = 0.5;
    auto y = loki::test::whiteNoise(2000, SIGMA);
    for (auto& v : y) {
        v += LEVEL;
    }
    // Very small q: the filter acts as a running mean.
    const KalmanFilter kf(KalmanModelBuilder::localLevel(1.0e-8, SIGMA * SIGMA));
    const auto steps = kf.run(y);
    REQUIRE_THAT(steps.back().xFilt(0), WithinAbs(LEVEL, 0.05));
    REQUIRE(steps.back().PFilt(0, 0) < steps.front().PFilt(0, 0));
}

TEST_CASE("KalmanFilter: NaN epoch is a predict-only step", "[kalman]")
{
    const KalmanFilter kf(KalmanModelBuilder::localLevel(1.0e-2, 1.0e-2));
    std::vector<double> y{1.0, 1.1, std::numeric_limits<double>::quiet_NaN(), 0.9, 1.0};
    const auto steps = kf.run(y);
    REQUIRE(steps.size() == y.size());
    REQUIRE_FALSE(steps[2].hasObservation);
    REQUIRE(std::isnan(steps[2].innovation));
    REQUIRE_THAT(steps[2].xFilt(0), WithinAbs(steps[2].xPred(0), 1.0e-12));
    REQUIRE(steps[2].PFilt(0, 0) > steps[1].PFilt(0, 0));
    REQUIRE(steps[3].hasObservation);
}

TEST_CASE("KalmanFilter: covariance stays symmetric positive", "[kalman]")
{
    const KalmanFilter kf(KalmanModelBuilder::localTrend(1.0, 1.0e-3, 1.0e-2));
    const auto y = loki::test::randomWalk(300, 0.1);
    for (const auto& s : kf.run(y)) {
        REQUIRE((s.PFilt - s.PFilt.transpose()).cwiseAbs().maxCoeff() < 1.0e-10);
        REQUIRE(s.PFilt(0, 0) > 0.0);
        REQUIRE(s.PFilt(1, 1) > 0.0);
    }
}

TEST_CASE("KalmanFilter: local trend follows a linear ramp", "[kalman]")
{
    constexpr double SLOPE = 0.02;
    std::vector<double> y(500);
    for (std::size_t i = 0; i < y.size(); ++i) {
        y[i] = SLOPE * static_cast<double>(i);
    }
    const KalmanFilter kf(KalmanModelBuilder::localTrend(1.0, 1.0e-8, 1.0e-4));
    const auto steps = kf.run(y);
    REQUIRE_THAT(steps.back().xFilt(0), WithinAbs(y.back(), 1.0e-2));
    REQUIRE_THAT(steps.back().xFilt(1), WithinAbs(SLOPE, 1.0e-3));
}

TEST_CASE("RtsSmoother: last smoothed state equals last filtered state", "[kalman][rts]")
{
    const auto model = KalmanModelBuilder::localLevel(1.0e-3, 1.0e-2);
    const KalmanFilter kf(model);
    const auto y = loki::test::add(std::vector<double>(300, 2.0),
                                   loki::test::whiteNoise(300, 0.1));
    const auto fs = kf.run(y);
    const auto ss = RtsSmoother(model).smooth(fs);
    REQUIRE(ss.size() == fs.size());
    REQUIRE_THAT(ss.back().xSmooth(0), WithinAbs(fs.back().xFilt(0), 1.0e-12));
}

TEST_CASE("RtsSmoother: smoothed variance does not exceed filtered variance", "[kalman][rts]")
{
    const auto model = KalmanModelBuilder::localLevel(1.0e-3, 1.0e-2);
    const auto fs = KalmanFilter(model).run(loki::test::randomWalk(200, 0.05));
    const auto ss = RtsSmoother(model).smooth(fs);
    for (std::size_t t = 0; t < fs.size(); ++t) {
        REQUIRE(ss[t].PSmooth(0, 0) <= fs[t].PFilt(0, 0) + 1.0e-15);
    }
}
