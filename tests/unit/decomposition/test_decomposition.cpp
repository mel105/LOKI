#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <loki/decomposition/classicalDecomposer.hpp>
#include <loki/decomposition/decompositionResult.hpp>
#include <loki/decomposition/stlDecomposer.hpp>

#include <loki_test/synthetic.hpp>

#include <cmath>
#include <vector>

using namespace loki;
using Catch::Matchers::WithinAbs;

namespace {

constexpr int PERIOD = 12;
constexpr std::size_t N = 20 * PERIOD;

struct Truth {
    std::vector<double> y, trend, seasonal;
};

Truth makeTruth()
{
    Truth t;
    t.seasonal = loki::test::sine(N, 1.0, PERIOD, 3.0);
    const auto noise = loki::test::whiteNoise(N, 0.05);
    t.trend.resize(N);
    t.y.resize(N);
    for (std::size_t i = 0; i < N; ++i) {
        t.trend[i] = 10.0 + 0.05 * static_cast<double>(i);
        t.y[i]     = t.trend[i] + t.seasonal[i] + noise[i];
    }
    return t;
}

void requireAdditive(const DecompositionResult& r, const std::vector<double>& y)
{
    REQUIRE(r.trend.size()    == y.size());
    REQUIRE(r.seasonal.size() == y.size());
    REQUIRE(r.residual.size() == y.size());
    for (std::size_t i = 0; i < y.size(); ++i) {
        if (std::isnan(r.trend[i])) {
            continue;
        }
        REQUIRE_THAT(r.trend[i] + r.seasonal[i] + r.residual[i], WithinAbs(y[i], 1.0e-9));
    }
}

// Max error of a component over the interior (half a period from each end).
double interiorMaxError(const std::vector<double>& est, const std::vector<double>& truth)
{
    double m = 0.0;
    for (std::size_t i = PERIOD; i + PERIOD < est.size(); ++i) {
        m = std::max(m, std::abs(est[i] - truth[i]));
    }
    return m;
}

} // namespace

TEST_CASE("ClassicalDecomposer: components add up to the series", "[decomposition][classical]")
{
    const auto t = makeTruth();
    const auto r = ClassicalDecomposer{}.decompose(loki::test::makeSeries(t.y), PERIOD);
    REQUIRE(r.method == DecompositionMethod::CLASSICAL);
    REQUIRE(r.period == PERIOD);
    requireAdditive(r, t.y);
}

TEST_CASE("ClassicalDecomposer: recovers linear trend and sinusoidal seasonal", "[decomposition][classical]")
{
    const auto t = makeTruth();
    const auto r = ClassicalDecomposer{}.decompose(loki::test::makeSeries(t.y), PERIOD);
    REQUIRE(interiorMaxError(r.trend,    t.trend)    < 0.1);
    REQUIRE(interiorMaxError(r.seasonal, t.seasonal) < 0.1);
}

TEST_CASE("ClassicalDecomposer: seasonal component is periodic", "[decomposition][classical]")
{
    const auto t = makeTruth();
    const auto r = ClassicalDecomposer{}.decompose(loki::test::makeSeries(t.y), PERIOD);
    for (std::size_t i = 0; i + PERIOD < N; ++i) {
        REQUIRE_THAT(r.seasonal[i + PERIOD], WithinAbs(r.seasonal[i], 1.0e-9));
    }
}

TEST_CASE("StlDecomposer: components add up to the series", "[decomposition][stl]")
{
    const auto t = makeTruth();
    const auto r = StlDecomposer{}.decompose(loki::test::makeSeries(t.y), PERIOD);
    REQUIRE(r.method == DecompositionMethod::STL);
    requireAdditive(r, t.y);
}

TEST_CASE("StlDecomposer: recovers trend and seasonal", "[decomposition][stl]")
{
    const auto t = makeTruth();
    const auto r = StlDecomposer{}.decompose(loki::test::makeSeries(t.y), PERIOD);
    REQUIRE(interiorMaxError(r.trend,    t.trend)    < 0.2);
    REQUIRE(interiorMaxError(r.seasonal, t.seasonal) < 0.2);
}

TEST_CASE("ClassicalDecomposer: even period, noise-free data is exact", "[decomposition][classical]")
{
    // 2 x MA(12) cancels a period-12 cycle and passes a linear trend exactly.
    std::vector<double> y(N);
    const auto s = loki::test::sine(N, 1.0, PERIOD, 3.0);
    for (std::size_t i = 0; i < N; ++i) {
        y[i] = 1.0 + 0.1 * static_cast<double>(i) + s[i];
    }
    const auto r = ClassicalDecomposer{}.decompose(loki::test::makeSeries(y), PERIOD);
    for (std::size_t i = PERIOD / 2; i + PERIOD / 2 < N; ++i) {
        REQUIRE_THAT(r.trend[i], WithinAbs(1.0 + 0.1 * static_cast<double>(i), 1.0e-9));
    }
}

TEST_CASE("ClassicalDecomposer: odd period, noise-free data is exact", "[decomposition][classical]")
{
    constexpr int P = 7;
    constexpr std::size_t M = 30 * P;
    std::vector<double> y(M);
    const auto s = loki::test::sine(M, 1.0, P, 2.0);
    for (std::size_t i = 0; i < M; ++i) {
        y[i] = 5.0 - 0.02 * static_cast<double>(i) + s[i];
    }
    const auto r = ClassicalDecomposer{}.decompose(loki::test::makeSeries(y), P);
    for (std::size_t i = P / 2; i + P / 2 < M; ++i) {
        REQUIRE_THAT(r.trend[i], WithinAbs(5.0 - 0.02 * static_cast<double>(i), 1.0e-9));
    }
}

TEST_CASE("StlDecomposer: robust default keeps the trend at both ends", "[decomposition][stl]")
{
    // Default config runs one robustness pass (nOuter = 1).
    const auto t = makeTruth();
    const auto r = StlDecomposer{}.decompose(loki::test::makeSeries(t.y), PERIOD);
    for (std::size_t i = 0; i < N; ++i) {
        REQUIRE_THAT(r.trend[i], WithinAbs(t.trend[i], 0.2));
    }
}

TEST_CASE("StlDecomposer: robustness weights suppress outliers", "[decomposition][stl]")
{
    auto t = makeTruth();
    t.y[60]  += 40.0;
    t.y[150] -= 40.0;
    StlDecomposer::Config plain;
    plain.nOuter = 0;
    StlDecomposer::Config robust;
    robust.nOuter = 3;
    const auto ts = loki::test::makeSeries(t.y);
    const auto r0 = StlDecomposer{plain}.decompose(ts, PERIOD);
    const auto r  = StlDecomposer{robust}.decompose(ts, PERIOD);

    // Without robustness the seasonal component absorbs the outliers.
    REQUIRE(interiorMaxError(r0.seasonal, t.seasonal) > 10.0);
    // With robustness they stay in the residual.
    REQUIRE(interiorMaxError(r.seasonal, t.seasonal) < 1.5);
    REQUIRE(interiorMaxError(r.trend, t.trend) < interiorMaxError(r0.trend, t.trend));
    REQUIRE(r.residual[60]  >  35.0);
    REQUIRE(r.residual[150] < -35.0);
}
