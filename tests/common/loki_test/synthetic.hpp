#pragma once

#include <loki/timeseries/timeSeries.hpp>
#include <loki/timeseries/timeStamp.hpp>

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numbers>
#include <random>
#include <vector>

/**
 * @brief Deterministic synthetic data generators for LOKI unit tests.
 *
 * Every generator takes an explicit seed so that test results are
 * reproducible. Tests must still use statistical tolerances: the exact
 * sequence of std::normal_distribution is implementation-defined.
 */
namespace loki::test {

/// MJD 51544 = 2000-01-01 00:00 UTC, inside the valid TimeStamp range.
inline constexpr double BASE_MJD = 51544.0;

/// Default seed used when a test does not care about the exact sequence.
inline constexpr std::uint32_t DEFAULT_SEED = 20261221U;

/**
 * @brief Gaussian white noise N(0, sigma^2).
 */
inline std::vector<double> whiteNoise(std::size_t n, double sigma,
                                      std::uint32_t seed = DEFAULT_SEED)
{
    std::mt19937 gen(seed);
    std::normal_distribution<double> dist(0.0, sigma);
    std::vector<double> out(n);
    for (auto& v : out) {
        v = dist(gen);
    }
    return out;
}

/**
 * @brief Uniform samples on the open interval (0, 1).
 */
inline std::vector<double> uniform01(std::size_t n, std::uint32_t seed = DEFAULT_SEED)
{
    std::mt19937 gen(seed);
    std::uniform_real_distribution<double> dist(0.0, 1.0);
    std::vector<double> out(n);
    for (auto& v : out) {
        do {
            v = dist(gen);
        } while (v <= 0.0);
    }
    return out;
}

/**
 * @brief AR(1) process x[t] = phi * x[t-1] + e[t], e ~ N(0, sigma^2).
 *
 * A burn-in of 200 samples is discarded so that the returned sequence
 * starts from the stationary distribution (for |phi| < 1).
 */
inline std::vector<double> ar1(std::size_t n, double phi, double sigma,
                               std::uint32_t seed = DEFAULT_SEED)
{
    constexpr std::size_t BURN_IN = 200;
    const auto e = whiteNoise(n + BURN_IN, sigma, seed);
    std::vector<double> x(n + BURN_IN, 0.0);
    for (std::size_t t = 1; t < x.size(); ++t) {
        x[t] = phi * x[t - 1] + e[t];
    }
    return {x.begin() + static_cast<std::ptrdiff_t>(BURN_IN), x.end()};
}

/**
 * @brief Random walk x[t] = x[t-1] + e[t], e ~ N(0, sigma^2), x[0] = e[0].
 */
inline std::vector<double> randomWalk(std::size_t n, double sigma,
                                      std::uint32_t seed = DEFAULT_SEED)
{
    auto x = whiteNoise(n, sigma, seed);
    for (std::size_t t = 1; t < n; ++t) {
        x[t] += x[t - 1];
    }
    return x;
}

/**
 * @brief Sampled sinusoid A * sin(2*pi*t/period + phase), t = i * step.
 */
inline std::vector<double> sine(std::size_t n, double step, double period,
                                double amplitude, double phase = 0.0)
{
    std::vector<double> out(n);
    for (std::size_t i = 0; i < n; ++i) {
        const double t = static_cast<double>(i) * step;
        out[i] = amplitude * std::sin(2.0 * std::numbers::pi * t / period + phase);
    }
    return out;
}

/**
 * @brief Element-wise sum of two equally long vectors.
 */
inline std::vector<double> add(std::vector<double> a, const std::vector<double>& b)
{
    for (std::size_t i = 0; i < a.size() && i < b.size(); ++i) {
        a[i] += b[i];
    }
    return a;
}

/**
 * @brief Equally spaced time axis t[i] = start + i * step.
 */
inline std::vector<double> timeAxis(std::size_t n, double step, double start = 0.0)
{
    std::vector<double> t(n);
    for (std::size_t i = 0; i < n; ++i) {
        t[i] = start + static_cast<double>(i) * step;
    }
    return t;
}

/**
 * @brief Build a TimeSeries from values with constant step [days].
 */
inline loki::TimeSeries makeSeries(const std::vector<double>& values,
                                   double stepDays = 1.0,
                                   double startMjd = BASE_MJD)
{
    loki::SeriesMetadata meta;
    meta.stationId     = "TEST";
    meta.componentName = "value";
    loki::TimeSeries ts(meta);
    ts.reserve(values.size());
    for (std::size_t i = 0; i < values.size(); ++i) {
        ts.append(::TimeStamp::fromMjd(startMjd + static_cast<double>(i) * stepDays),
                  values[i]);
    }
    return ts;
}

} // namespace loki::test
