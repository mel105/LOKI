#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <loki/core/duration.hpp>
#include <loki/core/exceptions.hpp>

using Catch::Matchers::WithinRel;
using loki::parseDurationSeconds;

TEST_CASE("parseDurationSeconds: supported units", "[duration]")
{
    CHECK_THAT(parseDurationSeconds("500ms"), WithinRel(0.5));
    CHECK_THAT(parseDurationSeconds("10s"),   WithinRel(10.0));
    CHECK_THAT(parseDurationSeconds("15min"), WithinRel(900.0));
    CHECK_THAT(parseDurationSeconds("6h"),    WithinRel(21600.0));
    CHECK_THAT(parseDurationSeconds("365d"),  WithinRel(365.0 * 86400.0));
    CHECK_THAT(parseDurationSeconds("1y"),    WithinRel(365.25 * 86400.0));
}

TEST_CASE("parseDurationSeconds: decimals and whitespace", "[duration]")
{
    CHECK_THAT(parseDurationSeconds("1.5y"),   WithinRel(1.5 * 365.25 * 86400.0));
    CHECK_THAT(parseDurationSeconds("  8h  "), WithinRel(28800.0));
    CHECK_THAT(parseDurationSeconds("2 d"),    WithinRel(2.0 * 86400.0));
    CHECK(parseDurationSeconds("0s") == 0.0);
}

TEST_CASE("parseDurationSeconds: invalid input throws ConfigException", "[duration]")
{
    CHECK_THROWS_AS(parseDurationSeconds(""),     loki::ConfigException);
    CHECK_THROWS_AS(parseDurationSeconds("   "),  loki::ConfigException);
    CHECK_THROWS_AS(parseDurationSeconds("d"),    loki::ConfigException);
    CHECK_THROWS_AS(parseDurationSeconds("10"),   loki::ConfigException);
    CHECK_THROWS_AS(parseDurationSeconds("10w"),  loki::ConfigException);
    CHECK_THROWS_AS(parseDurationSeconds("-5d"),  loki::ConfigException);
    CHECK_THROWS_AS(parseDurationSeconds("1.2.3h"), loki::ConfigException);
    CHECK_THROWS_AS(parseDurationSeconds("5days"),  loki::ConfigException);
}
