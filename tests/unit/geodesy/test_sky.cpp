#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <loki/core/exceptions.hpp>
#include <loki/geodesy/skyAnalyzer.hpp>
#include <loki/geodesy/skyConfigLoader.hpp>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <numbers>
#include <random>
#include <string>
#include <vector>

using namespace loki;
using namespace loki::geodesy;
using Catch::Matchers::WithinAbs;

namespace {

constexpr double TO_RAD = std::numbers::pi / 180.0;
constexpr double ARCSEC = TO_RAD / 3600.0;

SkyTime utc(int y, int m, int d, int h = 0, int min = 0, double s = 0.0)
{
    return {{y, m, d, h, min, s}, TimeScale::UTC};
}

/// Directory with a random name, tests can run at the same time.
struct Workspace {
    std::filesystem::path root = std::filesystem::temp_directory_path()
                               / ("loki_sky_" + std::to_string(std::random_device{}()));
    SkyAppConfig          cfg;

    explicit Workspace(const nlohmann::json& sky)
    {
        std::filesystem::create_directories(root / "INPUT");
        cfg.workspace    = root;
        cfg.csvDir       = root / "OUTPUT" / "CSV";
        cfg.protocolsDir = root / "OUTPUT" / "PROTOCOLS";
        std::filesystem::create_directories(cfg.csvDir);
        cfg.sky = SkyConfigLoader::parse(sky);
    }
    ~Workspace()
    {
        std::error_code ignored;
        std::filesystem::remove_all(root, ignored);
    }
    Workspace(const Workspace&)            = delete;
    Workspace& operator=(const Workspace&) = delete;

    void write(const std::string& name, const std::string& text) const
    {
        std::ofstream(root / "INPUT" / name) << text;
    }
    [[nodiscard]] bool has(const std::string& csv) const { return std::filesystem::exists(cfg.csvDir / csv); }
};

} // namespace

TEST_CASE("Time scales around a leap second", "[geodesy][sky]")
{
    const SkyTime before = utc(2016, 12, 31, 23, 59, 59.0);
    const SkyTime leap   = utc(2016, 12, 31, 23, 59, 60.0);
    const SkyTime after  = utc(2017, 1, 1);
    CHECK_THAT(after.secondsSince(before), WithinAbs(2.0, 1e-9));
    CHECK(before.plusSeconds(1.0).text(TimeScale::UTC, 0) == "2016-12-31 23:59:60");
    CHECK(leap.text(TimeScale::TAI, 0) == "2017-01-01 00:00:36");
    CHECK(after.text(TimeScale::GPS, 0) == "2017-01-01 00:00:18");
    CHECK(after.text(TimeScale::TT, 3) == "2017-01-01 00:01:09.184");
    CHECK_THAT(after.taiMinusUtc(), WithinAbs(37.0, 1e-9));
    // Bulletin C 52: UT1 - UTC jumps by one second too.
    CHECK_THAT(after.ut1MinusUtc() - before.ut1MinusUtc(), WithinAbs(1.0, 1e-3));
    CHECK_THROWS_AS(utc(2018, 12, 31, 23, 59, 60.0), LOKIException);
    CHECK_THROWS_AS(utc(2027, 2, 29), LOKIException);
    CHECK_THROWS_AS(utc(1971, 12, 31), LOKIException);
}

TEST_CASE("GPS week, Julian date and UT1", "[geodesy][sky]")
{
    const SkyTime t = utc(2024, 3, 15, 12);
    CHECK(t.gpsWeek() == 2305);
    CHECK_THAT(t.gpsSecondOfWeek(), WithinAbs(5 * 86400.0 + 43200.0 + 18.0, 1e-6));
    CHECK(t.dayOfYear() == 75);
    CHECK_THAT(t.julianDate(TimeScale::UTC).total(), WithinAbs(2460385.0, 1e-9));
    CHECK_THAT(SkyTime::fromGpsWeek(2305, 475218.0).secondsSince(t), WithinAbs(0.0, 1e-6));
    CHECK_THAT(SkyTime::fromJulianDate(t.julianDate(TimeScale::UT1), TimeScale::UT1).secondsSince(t),
               WithinAbs(0.0, 1e-6));
    CHECK(t.ut1Known());
    CHECK_FALSE(utc(2090, 1, 1).ut1Known());
    const SkyTime own({2090, 1, 1, 0, 0, 0.0}, TimeScale::UTC, 0.25);
    CHECK(own.ut1Known());
    CHECK_THAT(own.ut1MinusUtc(), WithinAbs(0.25, 1e-9));
    CHECK(timeScaleFromString("gps") == TimeScale::GPS);
    CHECK_THROWS_AS(timeScaleFromString("moon"), LOKIException);
}

TEST_CASE("Local time changes to summer time and back", "[geodesy][sky]")
{
    const TimeZone cet("CET");
    CHECK(cet.text(utc(2027, 3, 28, 0, 59, 59.0)) == "2027-03-28 01:59:59");
    CHECK(cet.text(utc(2027, 3, 28, 1)) == "2027-03-28 03:00:00");
    CHECK(cet.text(utc(2027, 10, 31, 1)) == "2027-10-31 02:00:00");
    CHECK_THAT(cet.toTime({2027, 7, 1, 12, 0, 0.0}).secondsSince(utc(2027, 7, 1, 10)), WithinAbs(0.0, 1e-6));
    // This hour does not exist.
    CHECK_THROWS_AS(cet.toTime({2027, 3, 28, 2, 30, 0.0}), LOKIException);
    CHECK(TimeZone("-03:30").text(utc(2027, 7, 1)) == "2027-06-30 20:30:00");
    CHECK_THROWS_AS(TimeZone("Mars"), LOKIException);
}

TEST_CASE("Sun agrees with the JPL ephemeris", "[geodesy][sky]")
{
    // Computed from DE421 with Skyfield; UT1 - UTC of the same table.
    struct Reference { SkyTime time; double azimuth, elevation; };
    const SkySite    site{48.15 * TO_RAD, 17.11 * TO_RAD, 180.0};
    const Reference  refs[] = {{utc(2027, 6, 21, 11), 183.662455744, 65.250538281},
                               {utc(2027, 12, 22, 8, 30), 147.491413478, 11.844175825}};
    const SunEphemeris sun(refs[0].time, refs[1].time);
    for (const Reference& r : refs) {
        const SunInSky s = sun.inSky(r.time, site);
        CHECK_THAT(s.elevation, WithinAbs(r.elevation * TO_RAD, 0.02 * ARCSEC));
        CHECK_THAT(s.azimuth, WithinAbs(r.azimuth * TO_RAD, 0.04 * ARCSEC));
    }
    CHECK_THROWS_AS(sun.coordinates(utc(2029, 1, 1)), LOKIException);
}

TEST_CASE("Seasons begin at the published minute", "[geodesy][sky]")
{
    const std::vector<SkyTime> s = seasons(2027);
    REQUIRE(s.size() == 4);
    const SkyTime published[] = {utc(2027, 3, 20, 20, 25), utc(2027, 6, 21, 14, 11), utc(2027, 9, 23, 6, 2),
                                 utc(2027, 12, 22, 2, 42)};
    for (std::size_t i = 0; i < 4; ++i) CHECK(std::abs(s[i].secondsSince(published[i])) < 40.0);
}

TEST_CASE("Refraction of the air", "[geodesy][sky]")
{
    const Atmosphere air;
    const double     lat = 48.0 * TO_RAD;
    // Bessel at 45 degrees for 10 C and 1013 hPa: 58 arcsec.
    CHECK_THAT(refraction(45.0 * TO_RAD, air, lat, 0.0) / ARCSEC, WithinAbs(58.2, 0.3));
    CHECK_THAT(refraction(90.0 * TO_RAD, air, lat, 0.0) / ARCSEC, WithinAbs(0.0, 1e-6));
    CHECK(refraction(0.0, air, lat, 0.0) / ARCSEC > 1950.0);
    CHECK(refraction(0.0, air, lat, 0.0) / ARCSEC < 2200.0);
    CHECK(refraction(10.0 * TO_RAD, air, lat, 2000.0) < refraction(10.0 * TO_RAD, air, lat, 0.0));
    const double seen = apparentElevation(5.0 * TO_RAD, air, lat, 300.0);
    CHECK_THAT(seen - refraction(seen, air, lat, 300.0), WithinAbs(5.0 * TO_RAD, 0.001 * ARCSEC));
    CHECK(std::isnan(apparentElevation(-5.0 * TO_RAD, air, lat, 300.0)));
}

TEST_CASE("Sunrise, sunset and the polar day", "[geodesy][sky]")
{
    const TimeZone zone("CET");
    const SkySite  home{48.7363 * TO_RAD, 19.1462 * TO_RAD, 405.0};
    const SkySite  north{69.65 * TO_RAD, 18.96 * TO_RAD, 50.0};

    const SunDay d = sunDays({2027, 1, 1}, {2027, 1, 1}, home, zone, 0.0).front();
    REQUIRE(d.sun.morning);
    REQUIRE(d.sun.evening);
    // Checked with DE421 to 0.01 s.
    CHECK(zone.text(*d.sun.morning) == "2027-01-01 07:36:20");
    CHECK(zone.text(*d.sun.evening) == "2027-01-01 15:57:31");
    CHECK_THAT(d.length, WithinAbs(d.sun.evening->secondsSince(*d.sun.morning), 1e-6));
    const SunInSky rise = SunEphemeris(d.noon, d.noon).inSky(*d.sun.morning, home);
    CHECK_THAT(rise.elevation + rise.semidiameter, WithinAbs(-34.0 / 60.0 * TO_RAD, 0.1 * ARCSEC));

    const SunDay hill = sunDays({2027, 1, 1}, {2027, 1, 1}, home, zone, 5.0 * TO_RAD).front();
    CHECK(hill.length < d.length);

    const SunDay summer = sunDays({2027, 6, 21}, {2027, 6, 21}, north, zone, 0.0).front();
    CHECK_FALSE(summer.sun.morning);
    CHECK(summer.length == 86400.0);
    const SunDay winter = sunDays({2027, 12, 21}, {2027, 12, 21}, north, zone, 0.0).front();
    CHECK_FALSE(winter.sun.evening);
    CHECK(winter.length == 0.0);
    CHECK(winter.civil.morning);
    CHECK(std::isnan(winter.riseAzimuth));
}

TEST_CASE("Daylight from the config to the tables", "[geodesy][sky]")
{
    const Workspace w({{"task", "daylight"}, {"time_zone", "CET"},
                       {"site", {{"name", "My town"}, {"lat", 48.7363}, {"lon", 19.1462}, {"h", 405.0}}},
                       {"daylight", {{"start", "2027-03-18"}, {"end", "2027-03-31"}}}});
    const DaylightResult r = SkyAnalyzer(w.cfg).runDaylight();
    CHECK(r.days.size() == 14);
    CHECK(r.seasons.size() == 1);
    CHECK_FALSE(r.paths.empty());
    CHECK(w.has("sky_My_town_days.csv"));
    CHECK(w.has("sky_My_town_paths.csv"));
    CHECK(std::filesystem::exists(w.cfg.protocolsDir / "sky_My_town_protocol.txt"));
}

TEST_CASE("Positions of the Sun from a file and from a range", "[geodesy][sky]")
{
    Workspace w({{"task", "sun"}, {"time_zone", "UTC"}, {"sun", {{"file", "p.csv"}}}});
    w.write("p.csv", "# place\nA;48.15;17.11;180;2027-06-21 11:00:00\nB;48.15;17.11;180;2027-06-21 23:00\n");
    const std::vector<SunReport> r = SkyAnalyzer(w.cfg).runSun(loadSunRequests(w.cfg));
    REQUIRE(r.size() == 2);
    CHECK_THAT(r[0].sky.elevation, WithinAbs(65.250538281 * TO_RAD, 0.02 * ARCSEC));
    CHECK(r[0].seenElevation > r[0].sky.elevation);
    CHECK(std::isnan(r[1].seenElevation));
    // The Sun goes around with 15 arcsec in a second: rates against the hour angle.
    const double speed = std::hypot(r[0].elevationRate, r[0].azimuthRate * std::cos(r[0].sky.elevation));
    CHECK_THAT(speed / ARCSEC, WithinAbs(15.0 * std::cos(r[0].coordinates.declination), 0.01));
    CHECK(w.has("sky_p_sun.csv"));

    const Workspace range({{"task", "sun"}, {"time_zone", "CET"},
                           {"sun", {{"start", "2027-06-21 04:00"}, {"end", "2027-06-21 05:00"}, {"step_minutes", 20.0}}}});
    CHECK(loadSunRequests(range.cfg).size() == 4);

    w.write("p.csv", "A;48.15;17.11;180\n");
    CHECK_THROWS_AS(loadSunRequests(w.cfg), LOKIException);
    w.write("p.csv", "A;98.15;17.11;180;2027-06-21 11:00:00\n");
    CHECK_THROWS_AS(loadSunRequests(w.cfg), LOKIException);
}

TEST_CASE("Times from a file in all formats", "[geodesy][sky]")
{
    const SkyTime expected = utc(2024, 3, 15, 12);
    const auto    first    = [](const nlohmann::json& time, const std::string& line) {
        const Workspace w({{"task", "time"}, {"time_zone", "CET"}, {"time", time}});
        w.write("t.csv", line + "\n");
        const std::vector<SkyTime> t = loadTimes(w.cfg);
        SkyAnalyzer(w.cfg).runTimes(t);
        CHECK(w.has("sky_t_times.csv"));
        CHECK(w.has("sky_t_ut1.csv"));
        return t.at(0);
    };
    CHECK_THAT(first({{"file", "t.csv"}, {"scale", "utc"}}, "2024-03-15 12:00:00").secondsSince(expected), WithinAbs(0.0, 1e-5));
    CHECK_THAT(first({{"file", "t.csv"}, {"scale", "local"}}, "2024-03-15 13:00:00").secondsSince(expected), WithinAbs(0.0, 1e-5));
    CHECK_THAT(first({{"file", "t.csv"}, {"scale", "utc"}, {"format", "jd"}}, "2460385.0").secondsSince(expected), WithinAbs(0.0, 1e-4));
    CHECK_THAT(first({{"file", "t.csv"}, {"scale", "utc"}, {"format", "mjd"}}, "60384.5").secondsSince(expected), WithinAbs(0.0, 1e-5));
    CHECK_THAT(first({{"file", "t.csv"}, {"format", "gps_week"}}, "2305;475218").secondsSince(expected), WithinAbs(0.0, 1e-5));
}

TEST_CASE("Wrong values of the config are refused", "[geodesy][sky]")
{
    CHECK_THROWS_AS(SkyConfigLoader::parse({{"task", "moon"}}), LOKIException);
    CHECK_THROWS_AS(SkyConfigLoader::parse({{"site", {{"lat", 91.0}}}}), LOKIException);
    CHECK_THROWS_AS(SkyConfigLoader::parse({{"ut1", "guess"}}), LOKIException);
    CHECK_THROWS_AS(SkyConfigLoader::parse({{"task", "daylight"}, {"daylight", {{"horizon_deg", 60.0}}}}), LOKIException);
    const Workspace w({{"task", "daylight"}, {"daylight", {{"start", "2027-02-30"}, {"end", "2027-03-02"}}}});
    CHECK_THROWS_AS(SkyAnalyzer(w.cfg).daylight(), LOKIException);
}
