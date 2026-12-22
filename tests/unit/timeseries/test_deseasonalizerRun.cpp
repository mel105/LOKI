#include <loki/timeseries/deseasonalizer.hpp>
#include <loki/timeseries/timeSeries.hpp>
#include <loki/timeseries/timeStamp.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <cmath>
#include <limits>
#include <numbers>

using namespace loki;
using Catch::Matchers::WithinAbs;

namespace {

constexpr int    N_YEARS        = 6;
constexpr int    DAYS_PER_YEAR  = 365;
constexpr double AMPLITUDE      = 2.0;
constexpr double DAYS_PER_CYCLE = 365.25;

/// Daily series with a pure annual sine, starting 2000-01-01.
TimeSeries annualSine()
{
    TimeSeries ts;
    const double mjd0 = TimeStamp(2000, 1, 1).mjd();
    for (int d = 0; d < N_YEARS * DAYS_PER_YEAR; ++d) {
        const double v = AMPLITUDE * std::sin(2.0 * std::numbers::pi * d / DAYS_PER_CYCLE);
        ts.append(TimeStamp::fromMjd(mjd0 + d), v);
    }
    return ts;
}

} // namespace

TEST_CASE("Deseasonalizer::strategyFromString maps config names", "[deseasonalizer]")
{
    CHECK(Deseasonalizer::strategyFromString("median_year")    == Deseasonalizer::Strategy::MEDIAN_YEAR);
    CHECK(Deseasonalizer::strategyFromString("moving_average") == Deseasonalizer::Strategy::MOVING_AVERAGE);
    CHECK(Deseasonalizer::strategyFromString("none")           == Deseasonalizer::Strategy::NONE);
    CHECK(Deseasonalizer::strategyFromString("unknown")        == Deseasonalizer::Strategy::NONE);
}

TEST_CASE("Deseasonalizer::run with none keeps values and NaN", "[deseasonalizer]")
{
    TimeSeries ts;
    ts.append(TimeStamp(2020, 1, 1), 1.0);
    ts.append(TimeStamp(2020, 1, 2), std::numeric_limits<double>::quiet_NaN());
    ts.append(TimeStamp(2020, 1, 3), 3.0);

    DeseasonalizationConfig cfg;
    cfg.strategy = "none";
    const Deseasonalizer::Result r = Deseasonalizer::run(ts, cfg);

    REQUIRE(r.residuals.size() == 3);
    REQUIRE(r.seasonal.size() == 3);
    CHECK(r.residuals[0] == 1.0);
    CHECK(std::isnan(r.residuals[1]));
    CHECK(r.residuals[2] == 3.0);
    CHECK(r.seasonal[1] == 0.0);
    CHECK(r.series.size() == 3);
}

TEST_CASE("Deseasonalizer::run with median_year removes an annual cycle", "[deseasonalizer]")
{
    const TimeSeries ts = annualSine();
    DeseasonalizationConfig cfg;
    cfg.strategy           = "median_year";
    cfg.medianYearMinYears = 3;
    const Deseasonalizer::Result r = Deseasonalizer::run(ts, cfg);

    REQUIRE(r.residuals.size() == ts.size());
    // Mid-series epoch, far from the edges of the profile.
    const std::size_t mid = ts.size() / 2;
    CHECK_THAT(r.residuals[mid], WithinAbs(0.0, 0.1));
    CHECK_THAT(r.seasonal[mid], WithinAbs(ts[mid].value, 0.1));
}
