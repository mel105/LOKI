#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>

#include <loki/homogeneity/seriesAdjuster.hpp>
#include <loki/homogeneity/changePointResult.hpp>
#include <loki/timeseries/timeSeries.hpp>
#include <loki/timeseries/timeStamp.hpp>
#include <loki/core/exceptions.hpp>

#include <cmath>
#include <vector>

using Catch::Approx;
using loki::TimeSeries;
using loki::SeriesMetadata;
// TimeStamp is in global namespace (not loki::)
using loki::homogeneity::ChangePoint;
using loki::homogeneity::SeriesAdjuster;

// ---------------------------------------------------------------------------
// Helpers
// ---------------------------------------------------------------------------

/**
 * Builds a daily TimeSeries starting at startMjd with the given values.
 * Optional series name (default "test").
 */
static TimeSeries makeSeries(double                     startMjd,
                              const std::vector<double>& vals,
                              const std::string&         name = "test")
{
    TimeSeries ts;
    SeriesMetadata meta;
    meta.componentName = name;
    ts.setMetadata(meta);
    for (std::size_t i = 0; i < vals.size(); ++i) {
        TimeStamp t = TimeStamp::fromMjd(startMjd + static_cast<double>(i));
        ts.append(t, vals[i]);
    }
    return ts;
}

/**
 * Builds a ChangePoint with the given globalIndex and shift.
 * mjd and pValue are set to plausible defaults.
 */
static ChangePoint makeCP(std::size_t globalIndex, double shift,
                           double mjd = 0.0, double pValue = 0.01)
{
    return ChangePoint{globalIndex, mjd, shift, pValue};
}

/// Adjuster config with the oldest segment as reference.
static loki::homogeneity::SeriesAdjusterConfig firstRef()
{
    loki::homogeneity::SeriesAdjusterConfig cfg;
    cfg.reference = loki::homogeneity::AdjustmentReference::FIRST;
    return cfg;
}

/// Adjuster config with the newest segment as reference.
static loki::homogeneity::SeriesAdjusterConfig lastRef()
{
    loki::homogeneity::SeriesAdjusterConfig cfg;
    cfg.reference = loki::homogeneity::AdjustmentReference::LAST;
    return cfg;
}

// ---------------------------------------------------------------------------
// Tests -- reference = FIRST
// ---------------------------------------------------------------------------

TEST_CASE("SeriesAdjuster: empty changePoints returns copy of original", "[seriesadjuster]")
{
    const std::vector<double> vals{1.0, 2.0, 3.0, 4.0, 5.0};
    const auto ts = makeSeries(51544.0, vals);

    SeriesAdjuster adjuster{firstRef()};
    const auto result = adjuster.adjust(ts, {});

    REQUIRE(result.size() == vals.size());
    for (std::size_t i = 0; i < vals.size(); ++i) {
        CHECK(result[i].value == Approx(vals[i]));
    }
}

TEST_CASE("SeriesAdjuster: empty changePoints still appends _adj suffix", "[seriesadjuster]")
{
    const auto ts = makeSeries(51544.0, {1.0, 2.0, 3.0}, "pressure");

    SeriesAdjuster adjuster{firstRef()};
    const auto result = adjuster.adjust(ts, {});

    CHECK(result.metadata().componentName == "pressure_adj");
}

TEST_CASE("SeriesAdjuster: single change point - left segment unchanged, right shifted", "[seriesadjuster]")
{
    // Series: [10, 10, 10, 12, 12] with change point at index 3, shift = +2.0
    // (shift = meanAfter - meanBefore).
    // Reference = first segment [0, 1, 2], left unchanged.
    // Right segment [3, 4] is decreased by 2.0 to match the reference level.
    const std::vector<double> vals{10.0, 10.0, 10.0, 12.0, 12.0};
    const auto ts = makeSeries(51544.0, vals);

    const std::vector<ChangePoint> cps{makeCP(3, 2.0)};

    SeriesAdjuster adjuster{firstRef()};
    const auto result = adjuster.adjust(ts, cps);

    REQUIRE(result.size() == vals.size());

    // Left of change point: reference, no correction
    CHECK(result[0].value == Approx(10.0));
    CHECK(result[1].value == Approx(10.0));
    CHECK(result[2].value == Approx(10.0));

    // Change point and to the right: corrected by -2.0
    CHECK(result[3].value == Approx(10.0));
    CHECK(result[4].value == Approx(10.0));
}

TEST_CASE("SeriesAdjuster: two change points - cumulative shifts applied correctly", "[seriesadjuster]")
{
    // Segments: [0,1] (reference) | [2,3] | [4,5]
    // CP at index 2, shift = 1.0
    // CP at index 4, shift = 2.0
    // Segment 0 ([0,1]): reference, correction = 0.0
    // Segment 1 ([2,3]): correction = 1.0
    // Segment 2 ([4,5]): correction = 1.0 + 2.0 = 3.0
    const std::vector<double> vals{10.0, 10.0, 11.0, 11.0, 13.0, 13.0};
    const auto ts = makeSeries(51544.0, vals);

    const std::vector<ChangePoint> cps{makeCP(2, 1.0), makeCP(4, 2.0)};

    SeriesAdjuster adjuster{firstRef()};
    const auto result = adjuster.adjust(ts, cps);

    REQUIRE(result.size() == vals.size());

    CHECK(result[0].value == Approx(10.0));  // reference
    CHECK(result[1].value == Approx(10.0));  // reference
    CHECK(result[2].value == Approx(10.0));  // 11 - 1
    CHECK(result[3].value == Approx(10.0));  // 11 - 1
    CHECK(result[4].value == Approx(10.0));  // 13 - 3
    CHECK(result[5].value == Approx(10.0));  // 13 - 3
}

TEST_CASE("SeriesAdjuster: unordered change points give same result as ordered", "[seriesadjuster]")
{
    const std::vector<double> vals{10.0, 10.0, 11.0, 11.0, 12.0, 12.0};
    const auto ts = makeSeries(51544.0, vals);

    SeriesAdjuster adjuster{firstRef()};

    const auto ordered   = adjuster.adjust(ts, {makeCP(2, 1.0), makeCP(4, 2.0)});
    const auto unordered = adjuster.adjust(ts, {makeCP(4, 2.0), makeCP(2, 1.0)});

    REQUIRE(ordered.size() == unordered.size());
    for (std::size_t i = 0; i < ordered.size(); ++i) {
        CHECK(ordered[i].value == Approx(unordered[i].value));
    }
}

TEST_CASE("SeriesAdjuster: change point at index 0 - no reference segment, all points corrected", "[seriesadjuster]")
{
    // A change point at index 0 leaves the first (reference) segment empty.
    // Every point belongs to segment 1 and receives correction = shift.
    const std::vector<double> vals{5.0, 6.0, 7.0};
    const auto ts = makeSeries(51544.0, vals);

    const std::vector<ChangePoint> cps{makeCP(0, 3.0)};

    SeriesAdjuster adjuster{firstRef()};
    const auto result = adjuster.adjust(ts, cps);

    CHECK(result[0].value == Approx(2.0));
    CHECK(result[1].value == Approx(3.0));
    CHECK(result[2].value == Approx(4.0));
}

TEST_CASE("SeriesAdjuster: change point at last index - only last point corrected", "[seriesadjuster]")
{
    // CP at index 4 (last), shift = 1.0
    // Points [0..3] are the reference; point [4] gets correction 1.0.
    const std::vector<double> vals{10.0, 10.0, 10.0, 10.0, 11.0};
    const auto ts = makeSeries(51544.0, vals);

    const std::vector<ChangePoint> cps{makeCP(4, 1.0)};

    SeriesAdjuster adjuster{firstRef()};
    const auto result = adjuster.adjust(ts, cps);

    for (std::size_t i = 0; i < vals.size(); ++i) {
        CHECK(result[i].value == Approx(10.0));
    }
}

TEST_CASE("SeriesAdjuster: out-of-range globalIndex throws AlgorithmException", "[seriesadjuster]")
{
    const auto ts = makeSeries(51544.0, {1.0, 2.0, 3.0});

    SeriesAdjuster adjuster{firstRef()};

    CHECK_THROWS_AS(adjuster.adjust(ts, {makeCP(3, 1.0)}),  loki::AlgorithmException);
    CHECK_THROWS_AS(adjuster.adjust(ts, {makeCP(99, 1.0)}), loki::AlgorithmException);
}

TEST_CASE("SeriesAdjuster: metadata name gets _adj suffix", "[seriesadjuster]")
{
    const auto ts = makeSeries(51544.0, {1.0, 2.0, 3.0, 4.0}, "iwv");

    SeriesAdjuster adjuster{firstRef()};
    const auto result = adjuster.adjust(ts, {makeCP(2, 0.5)});

    CHECK(result.metadata().componentName == "iwv_adj");
}

TEST_CASE("SeriesAdjuster: timestamps and flags are preserved unchanged", "[seriesadjuster]")
{
    TimeSeries ts;
    SeriesMetadata meta;
    meta.componentName = "gnss";
    ts.setMetadata(meta);

    TimeStamp t0 = TimeStamp::fromMjd(51544.0);
    TimeStamp t1 = TimeStamp::fromMjd(51545.0);
    TimeStamp t2 = TimeStamp::fromMjd(51546.0);

    ts.append(t0, 1.0, 0);
    ts.append(t1, 2.0, 1);
    ts.append(t2, 3.0, 2);

    SeriesAdjuster adjuster{firstRef()};
    const auto result = adjuster.adjust(ts, {makeCP(2, 0.5)});

    CHECK(result[0].time.mjd() == Approx(t0.mjd()));
    CHECK(result[1].time.mjd() == Approx(t1.mjd()));
    CHECK(result[2].time.mjd() == Approx(t2.mjd()));

    CHECK(result[0].flag == 0);
    CHECK(result[1].flag == 1);
    CHECK(result[2].flag == 2);
}

TEST_CASE("SeriesAdjuster: negative shift correctly raises values in right segment", "[seriesadjuster]")
{
    // Level drops from 13 to 10 at index 2: shift = meanAfter - meanBefore = -3.0.
    // Right segment: adjusted = original - (-3.0) = original + 3.0
    const std::vector<double> vals{13.0, 13.0, 10.0, 10.0};
    const auto ts = makeSeries(51544.0, vals);

    SeriesAdjuster adjuster{firstRef()};
    const auto result = adjuster.adjust(ts, {makeCP(2, -3.0)});

    CHECK(result[0].value == Approx(13.0));
    CHECK(result[1].value == Approx(13.0));
    CHECK(result[2].value == Approx(13.0));
    CHECK(result[3].value == Approx(13.0));
}

// ---------------------------------------------------------------------------
// Tests -- reference = LAST
// ---------------------------------------------------------------------------

TEST_CASE("SeriesAdjuster: default reference is LAST", "[seriesadjuster]")
{
    const SeriesAdjuster::Config cfg{};
    CHECK(cfg.reference == loki::homogeneity::AdjustmentReference::LAST);
}

TEST_CASE("SeriesAdjuster LAST: single change point - right unchanged, left shifted", "[seriesadjuster]")
{
    // Level rises 10 -> 12 at index 3 (shift = +2). Left segment raised by 2.
    const std::vector<double> vals{10.0, 10.0, 10.0, 12.0, 12.0};
    const auto ts = makeSeries(51544.0, vals);

    SeriesAdjuster adjuster{lastRef()};
    const auto result = adjuster.adjust(ts, {makeCP(3, 2.0)});

    REQUIRE(result.size() == vals.size());
    for (std::size_t i = 0; i < vals.size(); ++i) {
        CHECK(result[i].value == Approx(12.0));
    }
}

TEST_CASE("SeriesAdjuster LAST: two change points - cumulative shifts applied correctly", "[seriesadjuster]")
{
    // Segments: [0,1] | [2,3] | [4,5] (reference)
    // Segment 0: +1 +2 = +3, segment 1: +2, segment 2: 0
    const std::vector<double> vals{10.0, 10.0, 11.0, 11.0, 13.0, 13.0};
    const auto ts = makeSeries(51544.0, vals);

    SeriesAdjuster adjuster{lastRef()};
    const auto result = adjuster.adjust(ts, {makeCP(4, 2.0), makeCP(2, 1.0)});

    REQUIRE(result.size() == vals.size());
    for (std::size_t i = 0; i < vals.size(); ++i) {
        CHECK(result[i].value == Approx(13.0));
    }
}

TEST_CASE("SeriesAdjuster LAST: negative shift lowers values in left segment", "[seriesadjuster]")
{
    // Level drops 13 -> 10 at index 2 (shift = -3). Left segment lowered by 3.
    const std::vector<double> vals{13.0, 13.0, 10.0, 10.0};
    const auto ts = makeSeries(51544.0, vals);

    SeriesAdjuster adjuster{lastRef()};
    const auto result = adjuster.adjust(ts, {makeCP(2, -3.0)});

    for (std::size_t i = 0; i < vals.size(); ++i) {
        CHECK(result[i].value == Approx(10.0));
    }
}

TEST_CASE("SeriesAdjuster LAST: change point at index 0 - series unchanged", "[seriesadjuster]")
{
    // Segment 0 is empty; all points are in the last (reference) segment.
    const std::vector<double> vals{5.0, 6.0, 7.0};
    const auto ts = makeSeries(51544.0, vals);

    SeriesAdjuster adjuster{lastRef()};
    const auto result = adjuster.adjust(ts, {makeCP(0, 3.0)});

    for (std::size_t i = 0; i < vals.size(); ++i) {
        CHECK(result[i].value == Approx(vals[i]));
    }
}
