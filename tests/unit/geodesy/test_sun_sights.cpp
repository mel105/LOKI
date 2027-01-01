#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <loki/core/exceptions.hpp>
#include <loki/geodesy/skyAnalyzer.hpp>
#include <loki/geodesy/skyConfigLoader.hpp>

#include <nlohmann/json.hpp>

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

const SkySite HOME{48.7363 * TO_RAD, 19.1462 * TO_RAD, 405.0};

// Exact sights computed from the JPL ephemeris DE421 and the refraction of SLALIB, not by LOKI.
// Azimuth of the target 214.56789 deg, tilt of the horizontal axis 12 arcsec.
const std::string AZIMUTH_SIGHTS =
    "2027-05-15 08:30:00.000000;1;left;149.75581136;279.74210000\n"
    "2027-05-15 08:31:35.000000;1;right;150.80430520;279.74210000\n"
    "2027-05-15 08:33:10.000000;2;left;350.46235098;79.74210000\n"
    "2027-05-15 08:34:45.000000;2;right;351.51737243;79.74210000\n"
    "2027-05-15 08:36:20.000000;1;left;151.18354183;279.74210000\n"
    "2027-05-15 08:37:55.000000;1;right;152.24538113;279.74210000\n"
    "2027-05-15 08:39:30.000000;2;left;351.90043557;79.74210000\n"
    "2027-05-15 08:41:05.000000;2;right;352.96919683;79.74210000\n"
    "2027-05-15 08:42:40.000000;1;left;152.63276418;279.74210000\n"
    "2027-05-15 08:44:15.000000;1;right;153.70874729;279.74210000\n"
    "2027-05-15 08:45:50.000000;2;left;353.36082443;79.74210000\n"
    "2027-05-15 08:47:25.000000;2;right;354.44413901;79.74210000\n";
// From HOME, index error of the vertical circle 18 arcsec.
const std::string ELEVATION_SIGHTS =
    "2027-05-15 08:00:00.000000;1;lower;70.07059645\n"
    "2027-05-15 08:01:20.000000;1;upper;69.24152948\n"
    "2027-05-15 08:02:40.000000;2;lower;330.40618245\n"
    "2027-05-15 08:04:00.000000;2;upper;331.23518844\n"
    "2027-05-15 10:30:00.000000;1;lower;44.37002185\n"
    "2027-05-15 10:31:20.000000;1;upper;43.59065172\n"
    "2027-05-15 10:32:40.000000;2;lower;356.00539739\n"
    "2027-05-15 10:34:00.000000;2;upper;356.78259725\n"
    "2027-05-15 12:45:00.000000;1;lower;33.48517176\n"
    "2027-05-15 12:46:20.000000;1;upper;32.91121949\n"
    "2027-05-15 12:47:40.000000;2;lower;366.47770774\n"
    "2027-05-15 12:49:00.000000;2;upper;367.04628093\n"
    "2027-05-15 15:30:00.000000;1;lower;50.63284560\n"
    "2027-05-15 15:31:20.000000;1;upper;50.26716573\n"
    "2027-05-15 15:32:40.000000;2;lower;348.91580577\n"
    "2027-05-15 15:34:00.000000;2;upper;349.28023063\n";

/// Directory with a random name, tests can run at the same time.
struct Workspace {
    std::filesystem::path root = std::filesystem::temp_directory_path()
                               / ("loki_sights_" + std::to_string(std::random_device{}()));
    SkyAppConfig          cfg;

    Workspace(const std::string& task, const std::string& file, nlohmann::json sights = nlohmann::json::object())
    {
        std::filesystem::create_directories(root / "INPUT");
        cfg.workspace    = root;
        cfg.csvDir       = root / "OUTPUT" / "CSV";
        cfg.protocolsDir = root / "OUTPUT" / "PROTOCOLS";
        std::filesystem::create_directories(cfg.csvDir);
        sights["file"] = "s.csv";
        cfg.sky = SkyConfigLoader::parse({{"task", task}, {"time_zone", "CET"}, {"sights", sights},
                                          {"site", {{"lat", 48.7363}, {"lon", 19.1462}, {"h", 405.0}}}});
        std::ofstream(root / "INPUT" / "s.csv") << file;
    }
    ~Workspace()
    {
        std::error_code ignored;
        std::filesystem::remove_all(root, ignored);
    }
    Workspace(const Workspace&)            = delete;
    Workspace& operator=(const Workspace&) = delete;
};

SightAccuracy usual()
{
    return {10.0 * ARCSEC, 0.3, 0.3, 5.0 * ARCSEC, 20.0 * ARCSEC, 10.0, 0.02};
}

double metresApart(const SkySite& a, const SkySite& b)
{
    constexpr double R = 6.37e6;
    return R * std::hypot(a.latitude - b.latitude, (a.longitude - b.longitude) * std::cos(a.latitude));
}

/// Elevations of the centre of the Sun in one face, without errors.
std::vector<SunSight> simulated(const SkySite& at, const std::vector<double>& hours)
{
    const SkyTime      day({2027, 5, 15, 0, 0, 0.0}, TimeScale::UTC);
    const SunEphemeris sun(day, day.plusSeconds(86400.0));
    std::vector<SunSight> out;
    for (const double h : hours) {
        SunSight s;
        s.time = day.plusSeconds(3600.0 * h);
        s.sun  = apparentElevation(sun.inSky(s.time, at).elevation, {}, at.latitude, at.height);
        out.push_back(s);
    }
    return out;
}

} // namespace

TEST_CASE("Azimuth of a target agrees with independent sights", "[geodesy][sky]")
{
    const Workspace     w("azimuth", AZIMUTH_SIGHTS);
    const TargetAzimuth r = SkyAnalyzer(w.cfg).runAzimuth(loadSights(w.cfg));
    CHECK_THAT(r.azimuth, WithinAbs(214.56789 * TO_RAD, 0.03 * ARCSEC));
    REQUIRE(r.adjustment.instrument);
    CHECK_THAT(std::abs(*r.adjustment.instrument), WithinAbs(12.0 * ARCSEC, 0.05 * ARCSEC));
    CHECK(r.adjustment.dof == 10);
    CHECK(r.adjustment.vTPv < 1.0e-3);
    CHECK(r.randomSigma < r.sigma);
    CHECK(std::filesystem::exists(w.cfg.csvDir / "sky_s_azimuth.csv"));
}

TEST_CASE("Watch correction and a gross error of an azimuth", "[geodesy][sky]")
{
    Workspace             w("azimuth", AZIMUTH_SIGHTS, {{"clock_correction_s", -2.0}});
    std::vector<SunSight> sights = loadSights(w.cfg);
    // The watch was 2 s ahead: put it back, the result must be the exact one.
    for (SunSight& s : sights) s.time = s.time.plusSeconds(2.0);
    sights[4].sun += 300.0 * ARCSEC;
    const TargetAzimuth r = targetAzimuth(sights, HOME, usual(), 0.01);
    CHECK_FALSE(r.adjustment.sights[4].used);
    CHECK_THAT(r.adjustment.sights[4].correction, WithinAbs(300.0 * ARCSEC, 0.1 * ARCSEC));
    CHECK_THAT(r.azimuth, WithinAbs(214.56789 * TO_RAD, 0.03 * ARCSEC));
    CHECK(r.adjustment.dof == 9);

    // The common error of the watch does not fall with more sights.
    const SightAccuracy clock{0.01 * ARCSEC, 0.0, 1.0, 0.0, 0.0, 0.0, 0.0};
    sights.erase(sights.begin() + 4);
    const SunEphemeris sun(sights[0].time, sights[0].time);
    const double rate = (sun.inSky(sights[0].time.plusSeconds(10.0), HOME).azimuth
                         - sun.inSky(sights[0].time.plusSeconds(-10.0), HOME).azimuth) / 20.0;
    CHECK_THAT(targetAzimuth({sights[0]}, HOME, clock, 0.01).sigma, WithinAbs(rate, 0.05 * ARCSEC));
    const SightAccuracy both{5.0 * ARCSEC, 0.0, 1.0, 0.0, 0.0, 0.0, 0.0};
    CHECK(targetAzimuth(sights, HOME, both, 0.01).sigma > 0.9 * rate);
    CHECK(targetAzimuth(sights, HOME, both, 0.01).randomSigma < 0.3 * rate);

    sights[0].time = sights[0].time.plusSeconds(43200.0);
    CHECK_THROWS_AS(targetAzimuth(sights, HOME, usual(), 0.01), DataException);
    CHECK_THROWS_AS(targetAzimuth({}, HOME, usual(), 0.01), DataException);
}

TEST_CASE("Position agrees with independent sights", "[geodesy][sky]")
{
    const Workspace w("position", ELEVATION_SIGHTS);
    const SunFix    r = SkyAnalyzer(w.cfg).runPosition(loadSights(w.cfg));
    CHECK(metresApart(r.site, HOME) < 1.0);
    REQUIRE(r.adjustment.instrument);
    CHECK_THAT(*r.adjustment.instrument, WithinAbs(18.0 * ARCSEC, 0.02 * ARCSEC));
    CHECK_FALSE(r.other);
    CHECK(r.randomCovariance.trace() < r.covariance.trace());
    CHECK(std::filesystem::exists(w.cfg.csvDir / "sky_s_position.csv"));
}

TEST_CASE("Position is found without an approximate one", "[geodesy][sky]")
{
    const SkySite wrong{-30.0 * TO_RAD, -60.0 * TO_RAD, 0.0};
    for (const SkySite& at : {SkySite{48.0 * TO_RAD, 19.0 * TO_RAD, 0.0}, SkySite{-35.0 * TO_RAD, 20.0 * TO_RAD, 0.0},
                              SkySite{69.0 * TO_RAD, 30.0 * TO_RAD, 0.0}}) {
        const SunFix r = sunFix(simulated(at, {7.0, 8.5, 10.0, 12.0, 13.5}), {}, wrong, usual(), 0.01);
        CHECK(metresApart(r.site, at) < 1.0);
        CHECK_FALSE(r.other);
    }
}

TEST_CASE("Two sights fit two places", "[geodesy][sky]")
{
    const std::vector<SunSight> sights = simulated(HOME, {7.0, 12.0});
    const SunFix                near   = sunFix(sights, {}, HOME, usual(), 0.01);
    CHECK(metresApart(near.site, HOME) < 1.0);
    REQUIRE(near.other);
    CHECK(metresApart(*near.other, HOME) > 1.0e6);
    // The other place as the expected one gives them in the other order.
    const SunFix far = sunFix(sights, {}, *near.other, usual(), 0.01);
    CHECK(metresApart(far.site, *near.other) < 100.0);
    CHECK_THROWS_AS(sunFix({sights[0]}, {}, HOME, usual(), 0.01), DataException);
}

TEST_CASE("Accuracy of the position agrees with a simulation", "[geodesy][sky]")
{
    constexpr int                    RUNS = 60;
    std::mt19937                     random(5);
    std::normal_distribution<double> g;
    const SightAccuracy              accuracy = usual();
    const std::vector<SunSight>      exact    = simulated(HOME, {6.0, 9.0, 12.0, 15.0});
    double                           sum      = 0.0;
    for (int run = 0; run < RUNS; ++run) {
        std::vector<SunSight> sights = exact;
        const double clock = accuracy.clock * g(random), index = accuracy.instrument * g(random);
        const double air = accuracy.refractionShare * g(random);
        for (SunSight& s : sights) {
            s.time = s.time.plusSeconds(clock + accuracy.time * g(random));
            s.sun += index + air * refraction(s.sun, {}, HOME.latitude, HOME.height) + accuracy.reading * g(random);
        }
        SightAccuracy assumed = accuracy;
        assumed.level         = 0.0;
        const SunFix          r = sunFix(sights, {}, HOME, assumed, 0.001);
        const Eigen::Vector2d d(6.37e6 * (r.site.latitude - HOME.latitude),
                                6.37e6 * std::cos(HOME.latitude) * (r.site.longitude - HOME.longitude));
        sum += d.dot(r.covariance.ldlt().solve(d)) / 2.0;
    }
    // Mean of a chi-square value per dimension is 1, its deviation here 0.13.
    CHECK_THAT(sum / RUNS, WithinAbs(1.0, 0.4));
}

TEST_CASE("Angles and lines of the sights", "[geodesy][sky]")
{
    CHECK_THAT(parseAngle("100.0", "gon", "x"), WithinAbs(90.0 * TO_RAD, 1e-12));
    CHECK_THAT(parseAngle("123 45 10.8", "dms", "x"), WithinAbs(123.753 * TO_RAD, 1e-12));
    CHECK_THAT(parseAngle("-0-30", "dms", "x"), WithinAbs(-0.5 * TO_RAD, 1e-12));
    CHECK_THROWS_AS(parseAngle("12 61 00", "dms", "x"), ParseException);
    CHECK_THROWS_AS(parseAngle("12 30", "deg", "x"), ParseException);

    const auto load = [](const std::string& task, const std::string& line, const nlohmann::json& sights) {
        const Workspace w(task, line + "\n", sights);
        return loadSights(w.cfg);
    };
    const nlohmann::json deg = {{"angle_unit", "deg"}};
    const SunSight       s   = load("position", "2027-05-15 08:00:00;2;upper;290.0", deg).front();
    CHECK_THAT(s.sun, WithinAbs(20.0 * TO_RAD, 1e-12));
    CHECK(s.face == 2);
    CHECK(s.edge == 1);
    CHECK_THROWS_AS(load("position", "2027-05-15 08:00:00;1;upper;290.0", deg), ParseException);
    CHECK_THROWS_AS(load("position", "2027-05-15 08:00:00;3;upper;70.0", deg), ParseException);
    CHECK_THROWS_AS(load("position", "2027-05-15 08:00:00;1;left;70.0", deg), ParseException);
    CHECK_THROWS_AS(load("azimuth", "2027-05-15 08:00:00;1;left;70.0", deg), ParseException);
    CHECK_THROWS_AS(load("azimuth", "# nothing", deg), DataException);
    CHECK_THROWS_AS(SkyConfigLoader::parse({{"task", "azimuth"}}), ConfigException);
    CHECK_THROWS_AS(SkyConfigLoader::parse({{"task", "azimuth"},
                    {"sights", {{"file", "a.csv"}, {"sigma_reading_arcsec", 0.0}}}}), ConfigException);
}
