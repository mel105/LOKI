#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <loki/core/exceptions.hpp>
#include <loki/geodesy/orbitAnalyzer.hpp>
#include <loki/geodesy/orbitConfigLoader.hpp>

#include <nlohmann/json.hpp>

#include <cmath>
#include <filesystem>
#include <fstream>
#include <memory>
#include <numbers>
#include <random>
#include <sstream>
#include <string>
#include <vector>

using namespace loki;
using namespace loki::geodesy;
using Catch::Matchers::WithinAbs;

namespace {

constexpr double PI = std::numbers::pi, TO_RAD = PI / 180.0, DAY = 86400.0, HOUR = 3600.0;

const std::string ISS1 = "1 25544U 98067A   19343.69339541  .00001764  00000-0  38792-4 0  9991";
const std::string ISS2 = "2 25544  51.6439 211.2001 0007417  17.6667  85.6398 15.50103472202482";

double apart(const OrbitState& a, const OrbitState& b) { return (a.position - b.position).norm(); }

std::shared_ptr<const EarthOrientation> earthFor(const SkyTime& a, const SkyTime& b)
{
    return std::make_shared<const EarthOrientation>(a, b);
}

NumericalOrbit integrated(const SkyTime& epoch, const OrbitState& s, const OrbitForces& f, double seconds)
{
    const SkyTime end = epoch.plusSeconds(seconds);
    const SkyTime &a = seconds < 0.0 ? end : epoch, &b = seconds < 0.0 ? epoch : end;
    return NumericalOrbit(epoch, s, f, earthFor(a, b), a, b);
}

OrbitAppConfig appConfig(const std::string& json, const std::filesystem::path& dir)
{
    OrbitAppConfig cfg;
    cfg.orbit        = OrbitConfigLoader::parse(nlohmann::json::parse(json));
    cfg.workspace    = dir;
    cfg.csvDir       = dir / "CSV";
    cfg.protocolsDir = dir / "PROTOCOLS";
    std::filesystem::create_directories(dir / "INPUT");
    std::filesystem::create_directories(cfg.csvDir);
    return cfg;
}

void writeFile(const std::filesystem::path& path, const std::string& text)
{
    std::filesystem::create_directories(path.parent_path());
    std::ofstream(path) << text;
}

/// Positions of an orbit with random errors of the given size in every axis.
std::vector<ObservedPosition> observe(const SatelliteOrbit& orbit, const SkyTime& first, double step, int count,
                                      double sigma, unsigned seed = 1)
{
    std::mt19937                  generator(seed);
    std::normal_distribution<>    error(0.0, 1.0);
    std::vector<ObservedPosition> out;
    for (int i = 0; i < count; ++i) {
        ObservedPosition o;
        o.time     = first.plusSeconds(i * step);
        o.position = orbit.at(o.time).position;
        for (int k = 0; k < 3; ++k) o.position[k] += sigma * error(generator);
        if (sigma > 0.0) o.covariance = sigma * sigma * Eigen::Matrix3d::Identity();
        out.push_back(o);
    }
    return out;
}

} // namespace

TEST_CASE("Equation of Kepler and the anomalies", "[geodesy][orbit]")
{
    for (const double e : {0.0, 0.001, 0.3, 0.72, 0.99}) {
        for (double m = -7.0; m < 7.0; m += 0.37) {
            const double E = eccentricAnomaly(m, e);
            REQUIRE_THAT(E - e * std::sin(E), WithinAbs(m, 1.0e-13));
            for (const AnomalyKind kind : {AnomalyKind::TRUE, AnomalyKind::ECCENTRIC}) {
                const double other = convertAnomaly(m, e, AnomalyKind::MEAN, kind);
                const double back  = convertAnomaly(other, e, kind, AnomalyKind::MEAN);
                REQUIRE_THAT(std::remainder(back - m, 2.0 * PI), WithinAbs(0.0, 1.0e-11));
            }
        }
    }
    CHECK_THROWS_AS(eccentricAnomaly(1.0, 1.0), DataException);
    CHECK_THROWS_AS(anomalyFromString("big"), ConfigException);
}

TEST_CASE("Elements from a state agree with a textbook", "[geodesy][orbit]")
{
    // Vallado, Fundamentals of Astrodynamics and Applications, example 2-5.
    const OrbitState    s{{6524834.0, 6862875.0, 6448296.0}, {4901.327, 5533.756, -1976.341}};
    const double        gm = 3.986004418e14;
    const OrbitElements e  = elementsFromState(s, gm);
    CHECK_THAT(e.semiMajorAxis, WithinAbs(36127343.0, 20.0));
    CHECK_THAT(e.eccentricity, WithinAbs(0.832853, 1.0e-6));
    CHECK_THAT(e.inclination / TO_RAD, WithinAbs(87.870, 1.0e-3));
    CHECK_THAT(e.node / TO_RAD, WithinAbs(227.898, 1.0e-3));
    CHECK_THAT(e.perigee / TO_RAD, WithinAbs(53.38, 1.0e-2));
    CHECK_THAT(convertAnomaly(e.meanAnomaly, e.eccentricity, AnomalyKind::MEAN, AnomalyKind::TRUE) / TO_RAD,
               WithinAbs(92.335, 1.0e-3));
}

TEST_CASE("Elements and state are inverse of each other", "[geodesy][orbit]")
{
    for (const double e : {0.0, 1.0e-7, 0.01, 0.74}) {
        for (const double i : {0.0, 1.0e-6, 51.6, 90.0, 116.0, 180.0}) {
            for (const double angle : {0.0, 75.0, 200.0, 355.0}) {
                const OrbitElements el{2.0e7, e, i * TO_RAD, angle * TO_RAD, (360.0 - angle) * TO_RAD, 1.3 * angle * TO_RAD};
                const OrbitState    s    = stateFromElements(el);
                const OrbitState    back = stateFromElements(elementsFromState(s));
                CAPTURE(e, i, angle);
                REQUIRE(apart(s, back) < 1.0e-5);
                REQUIRE((s.velocity - back.velocity).norm() < 1.0e-8);
            }
        }
    }
    CHECK_THROWS_AS(elementsFromState({{7.0e6, 0.0, 0.0}, {0.0, 12000.0, 0.0}}), DataException);
    CHECK_THROWS_AS(elementsFromState({{7.0e6, 0.0, 0.0}, {100.0, 0.0, 0.0}}), DataException);
    CHECK_THROWS_AS(stateFromElements({-1.0, 0.0, 0.0, 0.0, 0.0, 0.0}), DataException);
}

TEST_CASE("Attraction agrees with an independent library", "[geodesy][orbit]")
{
    // Python library brahe 1.10, model EGM2008.
    const Eigen::Vector3d place(4000.0e3, -3000.0e3, 4700.0e3);
    CHECK((GravityField(20).acceleration(place)
           - Eigen::Vector3d(-4.924804219766, 3.693830327812, -5.802946585618)).norm() < 1.0e-11);
    CHECK((GravityField(4).acceleration(place)
           - Eigen::Vector3d(-4.924712093758, 3.693710455508, -5.802837888745)).norm() < 1.0e-11);
    // Parts of the field give the whole.
    const Eigen::Vector3d point = GravityField(0).acceleration(place);
    const Eigen::Vector3d sum   = GravityField(8, true, false).acceleration(place)
                                + GravityField(8, false, true).acceleration(place) - point;
    CHECK((sum - GravityField(8).acceleration(place)).norm() < 1.0e-14);
    CHECK_THROWS_AS(GravityField(21), DataException);
}

TEST_CASE("Orientation of the Earth", "[geodesy][orbit]")
{
    const SkyTime          t({2024, 3, 15, 0, 0, 0.0}, TimeScale::UTC);
    const EarthOrientation earth(t, t.plusSeconds(DAY));
    // The IERS gives x = -0.0091, y = 0.3022 arcsec.
    CHECK_THAT(t.pole().x / TO_RAD * 3600.0, WithinAbs(-0.0091, 0.02));
    CHECK_THAT(t.pole().y / TO_RAD * 3600.0, WithinAbs(0.3022, 0.02));
    const OrbitState s{{7.0e6, 1.0e6, -2.0e6}, {1000.0, 7000.0, 500.0}};
    const SkyTime    at    = t.plusSeconds(40000.0);
    const OrbitState fixed = earth.toEarth(at, s);
    CHECK(apart(earth.toInertial(at, fixed), s) < 1.0e-7);
    // The velocity is the derivative of the position.
    const auto moved = [&](double dt) {
        return earth.toEarth(at.plusSeconds(dt), {s.position + dt * s.velocity, s.velocity}).position;
    };
    CHECK(((moved(1.0) - moved(-1.0)) / 2.0 - fixed.velocity).norm() < 1.0e-4);
    // Distances to the Sun in March and to the Moon.
    CHECK_THAT(earth.sun(at).norm(), WithinAbs(1.488e11, 2.0e8));
    CHECK(earth.moon(at).norm() > 3.56e8);
    CHECK(earth.moon(at).norm() < 4.07e8);
    CHECK_THROWS_AS(earth.toEarth(t.plusSeconds(3.0 * DAY)), DataException);
    CHECK_THROWS_AS(EarthOrientation(t, t.plusSeconds(-1.0)), DataException);

    const Eigen::Vector3d sun(1.5e11, 0.0, 0.0);
    CHECK(isSunlit({7.0e6, 0.0, 0.0}, sun));
    CHECK_FALSE(isSunlit({-7.0e6, 0.0, 0.0}, sun));
    CHECK(isSunlit({-7.0e6, 6.5e6, 0.0}, sun));
}

TEST_CASE("Integration without forces is the ellipse of Kepler", "[geodesy][orbit]")
{
    const SkyTime     epoch({2024, 3, 15, 0, 0, 0.0}, TimeScale::GPS);
    const OrbitForces none{0, false, false, false, false, 0.0};
    for (const double e : {0.001, 0.72}) {
        const OrbitState     s = stateFromElements({6.9e6 / (1.0 - e), e, 1.1, 0.5, 4.7, 2.0});
        const KeplerianOrbit exact(epoch, s);
        for (const double length : {DAY, -DAY}) {
            const NumericalOrbit orbit = integrated(epoch, s, none, length);
            for (int k = 0; k <= 97; ++k) {
                const SkyTime    t = epoch.plusSeconds(length * k / 97.0);
                const OrbitState a = orbit.at(t), b = exact.at(t);
                CAPTURE(e, k);
                REQUIRE(apart(a, b) < 1.0e-3);
                REQUIRE((a.velocity - b.velocity).norm() < 1.0e-4);
            }
        }
    }
}

TEST_CASE("Integration with forces agrees with an independent program", "[geodesy][orbit]")
{
    // Python: integrator DOP853 of SciPy, gravity of brahe, ephemeris DE421, UT1 and pole of the IERS.
    const SkyTime    epoch({2024, 3, 15, 0, 0, 0.0}, TimeScale::GPS);
    const OrbitState low{{6778.0e3, 0.0, 0.0}, {0.0, 4767.126846668, 6007.334069933}};
    const OrbitState lowEnd{{1689294.873838, -4128315.220830, -5095584.385435}, {7423.806228, 987.763889, 1652.601864}};
    const OrbitState a = integrated(epoch, low, {20, true, true, false, false, 0.0}, 12.0 * HOUR).at(epoch.plusSeconds(12.0 * HOUR));
    CHECK(apart(a, lowEnd) < 0.2);
    CHECK((a.velocity - lowEnd.velocity).norm() < 2.0e-4);

    const OrbitState high{{26560.0e3, 0.0, 0.0}, {0.0, 2221.816426045, 3173.548135598}};
    const OrbitState highEnd{{26542484.33001, 541610.3924695, 800415.9927702}, {-140.946086, 2220.449007, 3171.356666}};
    const OrbitState b = integrated(epoch, high, {12, true, true, true, true, 0.0}, DAY).at(epoch.plusSeconds(DAY));
    CHECK(apart(b, highEnd) < 0.3);

    // There and back again.
    const SkyTime    end  = epoch.plusSeconds(DAY);
    const OrbitState back = integrated(end, b, {12, true, true, true, true, 0.0}, -DAY).at(epoch);
    CHECK(apart(back, high) < 1.0e-2);
}

TEST_CASE("Flattening turns the orbit as the formula says", "[geodesy][orbit]")
{
    // A sun-synchronous orbit turns by 360 deg in a year.
    const OrbitElements   sunny{7078.0e3, 0.0012, 98.19 * TO_RAD, 1.0, 0.5, 0.0};
    const OrbitPrecession p = flatteningPrecession(sunny);
    CHECK_THAT(p.nodeRate * DAY / TO_RAD, WithinAbs(360.0 / 365.2422, 0.005));
    // The perigee stays at the critical inclination.
    const OrbitElements critical{26554.0e3, 0.72, std::acos(std::sqrt(0.2)), 1.0, 4.7, 0.0};
    CHECK_THAT(flatteningPrecession(critical).perigeeRate * DAY, WithinAbs(0.0, 1.0e-15));
}

TEST_CASE("Orbits that hit the Earth or fly away", "[geodesy][orbit]")
{
    const SkyTime     epoch({2024, 3, 15, 0, 0, 0.0}, TimeScale::UTC);
    const OrbitForces f{};
    CHECK_THROWS_AS(integrated(epoch, stateFromElements({8.0e6, 0.3, 1.0, 0.0, 0.0, PI}), f, DAY), DataException);
    CHECK_THROWS_AS(integrated(epoch, stateFromElements({1.5e8, 0.9, 1.0, 0.0, 0.0, 2.0}), f, 20.0 * DAY), DataException);
}

TEST_CASE("SGP4 gives the published verification values", "[geodesy][orbit]")
{
    // Vallado, Crawford, Hujsak, Kelso (2006), file tcppver.out: near Earth, deep space, sun-synchronous.
    struct Case {
        std::string     line1, line2;
        double          minutes;
        Eigen::Vector3d r, v;
    };
    const std::string A1 = "1 00005U 58002B   00179.78495062  .00000023  00000-0  28098-4 0  4753";
    const std::string A2 = "2 00005  34.2682 348.7242 1859667 331.7664  19.3264 10.82419157413667";
    const std::string B1 = "1 08195U 75081A   06176.33215444  .00000099  00000-0  11873-3 0   813";
    const std::string B2 = "2 08195  64.1586 279.0717 6877146 264.7651  20.2257  2.00491383225656";
    const std::string C1 = "1 28057U 03049A   06177.78615833  .00000060  00000-0  35940-4 0  1836";
    const std::string C2 = "2 28057  98.4283 247.6961 0000884  88.1964 271.9322 14.35478080140550";
    const std::vector<Case> cases{
        {A1, A2, 0.0, {7022.46529266, -1400.08296755, 0.03995155}, {1.893841015, 6.405893759, 4.534807250}},
        {A1, A2, 1080.0, {5568.53901181, 4492.06992591, 3863.87641983}, {-4.209106476, 5.159719888, 2.744852980}},
        {B1, B2, 360.0, {19089.29762968, 3107.89495018, 39958.14661370}, {-0.410308034, 1.640332277, -0.306873818}},
        {C1, C2, 360.0, {2801.25607157, 5455.03931333, -3692.12865695}, {-0.595095864, -3.951923117, -6.298799125}}};
    for (const Case& c : cases) {
        const TwoLineElements t    = parseTle("", c.line1, c.line2);
        const SkyTime         time = t.epoch.plusSeconds(60.0 * c.minutes);
        const TleOrbit        orbit(t, earthFor(time, time));
        const OrbitState      s = orbit.teme(time);
        CAPTURE(t.number, c.minutes);
        CHECK((s.position / 1000.0 - c.r).norm() < 2.0e-6);
        CHECK((s.velocity / 1000.0 - c.v).norm() < 2.0e-8);
    }
}

TEST_CASE("Two-line elements are checked", "[geodesy][orbit]")
{
    const TwoLineElements t = parseTle("ISS", ISS1, ISS2);
    CHECK(t.number == "25544");
    CHECK(t.epoch.text(TimeScale::UTC, 3) == "2019-12-09 16:38:29.363");
    CHECK_THAT(t.drag, WithinAbs(0.38792e-4, 1.0e-12));
    CHECK_THAT(t.eccentricity, WithinAbs(0.0007417, 1.0e-12));
    CHECK_THAT(t.meanMotion, WithinAbs(15.50103472, 1.0e-9));
    // Negative drag with an exponent.
    std::string drag = ISS1.substr(0, 53) + "-12345-3" + ISS1.substr(61, 7);
    CHECK_THAT(parseTle("", drag, ISS2).drag, WithinAbs(-0.12345e-3, 1.0e-15));

    std::string changed = ISS2;
    changed[10]         = '8';
    CHECK_THROWS_AS(parseTle("", ISS1, changed), ParseException);
    CHECK_THROWS_AS(parseTle("", ISS1.substr(0, 40), ISS2), ParseException);
    CHECK_THROWS_AS(parseTle("", ISS2, ISS1), ParseException);

    const auto path = std::filesystem::temp_directory_path() / "loki_test_orbit_tle.txt";
    writeFile(path, "0 ISS (ZARYA)\r\n" + ISS1 + "\r\n" + ISS2 + "\r\n\n" + ISS1 + "\n" + ISS2 + "\n");
    const std::vector<TwoLineElements> both = loadTles(path);
    REQUIRE(both.size() == 2);
    CHECK(both[0].name == "ISS (ZARYA)");
    CHECK(both[1].name == "25544");
    writeFile(path, "ISS\n" + ISS1 + "\n");
    CHECK_THROWS_AS(loadTles(path), ParseException);
    writeFile(path, "\n");
    CHECK_THROWS_AS(loadTles(path), DataException);
    std::filesystem::remove(path);
}

TEST_CASE("Passes of the ISS agree with Skyfield", "[geodesy][orbit]")
{
    const TwoLineElements t = parseTle("ISS", ISS1, ISS2);
    const SkyTime         first({2019, 12, 10, 0, 0, 0.0}, TimeScale::UTC), last = first.plusSeconds(DAY);
    const auto            earth = earthFor(first, last);
    const TleOrbit        orbit(t, earth);
    const SatelliteView   view(orbit, *earth, {48.7363 * TO_RAD, 19.1462 * TO_RAD, 405.0});
    const auto            passes = view.passes(first, last, 10.0 * TO_RAD);
    REQUIRE(passes.size() == 5);
    const auto second = [&](double h, double m, double s) { return 3600.0 * h + 60.0 * m + s; };
    CHECK_THAT(passes[0].rise.time.secondsSince(first), WithinAbs(second(9, 25, 48.43), 0.3));
    CHECK_THAT(passes[0].top.time.secondsSince(first), WithinAbs(second(9, 27, 22.02), 0.3));
    CHECK_THAT(passes[0].set.time.secondsSince(first), WithinAbs(second(9, 28, 56.07), 0.3));
    CHECK_THAT(passes[0].top.elevation / TO_RAD, WithinAbs(12.7822, 1.0e-3));
    CHECK_THAT(passes[0].top.azimuth / TO_RAD, WithinAbs(135.398, 1.0e-2));
    CHECK_THAT(passes[1].top.time.secondsSince(first), WithinAbs(second(11, 3, 33.81), 0.3));
    CHECK_THAT(passes[1].top.elevation / TO_RAD, WithinAbs(61.9322, 1.0e-3));
    // Only the last one is on the dark sky.
    CHECK_FALSE(passes[1].visibleFrom.has_value());
    REQUIRE(passes[4].visibleFrom.has_value());
    CHECK(passes[4].visibleTo->secondsSince(*passes[4].visibleFrom) > 300.0);
    // With a lower limit there are more passes, and the longer ones contain the shorter ones.
    const auto more = view.passes(first, last, 0.0);
    CHECK(more.size() >= passes.size());
    // An interval that begins in the middle of a pass.
    const auto cut = view.passes(passes[1].top.time, passes[1].top.time.plusSeconds(HOUR), 10.0 * TO_RAD);
    REQUIRE(cut.size() == 1);
    CHECK_FALSE(cut[0].risesInside);
    CHECK(cut[0].setsInside);
    CHECK_THAT(cut[0].set.time.secondsSince(passes[1].set.time), WithinAbs(0.0, 0.02));
}

TEST_CASE("Geostationary satellite stays on the sky", "[geodesy][orbit]")
{
    const SkyTime        first({2024, 3, 15, 0, 0, 0.0}, TimeScale::UTC), last = first.plusSeconds(DAY);
    const auto           earth = earthFor(first, last);
    // Over 19 deg east, turning with the Earth.
    const double         r = 42164170.0;
    const OrbitState     s = earth->toInertial(first, {{r * std::cos(19.0 * TO_RAD), r * std::sin(19.0 * TO_RAD), 0.0},
                                                       {0.0, 0.0, 0.0}});
    const KeplerianOrbit orbit(first, s);
    const SatelliteView  north(orbit, *earth, {48.7 * TO_RAD, 19.0 * TO_RAD, 0.0});
    const auto           passes = north.passes(first, last, 10.0 * TO_RAD);
    REQUIRE(passes.size() == 1);
    CHECK_FALSE(passes[0].risesInside);
    CHECK_FALSE(passes[0].setsInside);
    CHECK_THAT(passes[0].top.azimuth / TO_RAD, WithinAbs(180.0, 1.0));
    CHECK_THAT(passes[0].top.elevation / TO_RAD, WithinAbs(34.0, 1.0));
    const SatelliteView far(orbit, *earth, {0.0, -160.0 * TO_RAD, 0.0});
    CHECK(far.passes(first, last, 0.0).empty());
}

TEST_CASE("Analyzer reads orbits and writes the tables", "[geodesy][orbit]")
{
    const auto dir = std::filesystem::temp_directory_path() / "loki_test_orbit";
    std::filesystem::remove_all(dir);
    writeFile(dir / "INPUT" / "o.csv", "# comment\nA;2024-03-15 00:00:00;26560;0.01;55;40;30;10\n"
                                       "B;2024-03-15 06:00:00;7000;0.001;98;10;0;0\n");
    OrbitAppConfig cfg = appConfig(R"({"source": "elements", "file": "o.csv", "epoch_scale": "gps", "time_zone": "UTC",
        "interval": {"hours": 12, "step_minutes": 30}})", dir);
    const std::vector<OrbitInput> orbits = loadOrbits(cfg);
    REQUIRE(orbits.size() == 2);
    CHECK_THAT(elementsFromState(orbits[0].state).node / TO_RAD, WithinAbs(40.0, 1.0e-10));
    const OrbitTrack r = OrbitAnalyzer(cfg).runOrbit(orbits[0]);
    REQUIRE(r.points.size() == 25);
    CHECK(r.points.front().departure.norm() < 1.0e-6);
    CHECK(r.influences.size() == 4);
    // The flattening is the strongest force and the parts are close to the whole.
    CHECK(r.influences[0].distance.back() > 5.0 * r.influences[3].distance.back());
    CHECK_THAT(r.points.back().departure.norm() / r.influences[0].distance.back(), WithinAbs(1.0, 0.3));
    CHECK(std::filesystem::exists(dir / "CSV" / "orbit_o_track.csv"));
    CHECK(std::filesystem::exists(dir / "PROTOCOLS" / "orbit_o_track_protocol.txt"));

    // The state fixed to the Earth gives the same orbit.
    std::ostringstream line;
    line.precision(15);
    const OrbitState f = EarthOrientation(orbits[0].epoch, orbits[0].epoch).toEarth(orbits[0].epoch, orbits[0].state);
    line << "A;2024-03-15 00:00:00";
    for (int k = 0; k < 3; ++k) line << ";" << f.position[k];
    for (int k = 0; k < 3; ++k) line << ";" << f.velocity[k];
    writeFile(dir / "INPUT" / "s.csv", line.str() + "\n");
    cfg.orbit.source = "state";
    cfg.orbit.frame  = "ecef";
    cfg.orbit.file   = "s.csv";
    CHECK(apart(loadOrbits(cfg).front().state, orbits[0].state) < 1.0e-5);

    cfg.orbit.satellite = "C";
    CHECK_THROWS_AS(loadOrbits(cfg), DataException);
    cfg.orbit.satellite = "";
    writeFile(dir / "INPUT" / "s.csv", "A;2024-03-15;1;2;3\n");
    CHECK_THROWS_AS(loadOrbits(cfg), ParseException);

    // Passes of several satellites are in one table.
    cfg = appConfig(R"({"task": "passes", "source": "elements", "file": "o.csv", "time_zone": "UTC",
        "site": {"name": "X", "lat": 48, "lon": 17, "h": 100}})", dir);
    const auto passes = OrbitAnalyzer(cfg).runPasses(loadOrbits(cfg));
    REQUIRE(passes.size() == 2);
    CHECK_FALSE(passes[0].passes.empty());
    CHECK(std::filesystem::exists(dir / "CSV" / "orbit_o_sky.csv"));
    std::filesystem::remove_all(dir);
}

TEST_CASE("Shadow of the Earth and the pressure of the sunlight", "[geodesy][orbit]")
{
    const Eigen::Vector3d sun(1.496e11, 0.0, 0.0);
    CHECK(sunlitFraction({2.0e7, 0.0, 0.0}, sun) == 1.0);
    CHECK(sunlitFraction({-2.0e7, 0.0, 0.0}, sun) == 0.0);
    // At the edge of the cylinder one half of the Sun is covered.
    CHECK_THAT(sunlitFraction({-2.0e7, 6371000.0, 0.0}, sun), WithinAbs(0.5, 0.01));
    double before = 0.0;
    for (double y = 6.2e6; y < 6.6e6; y += 1.0e4) {
        const double now = sunlitFraction({-2.0e7, y, 0.0}, sun);
        REQUIRE(now >= before);
        before = now;
    }
    CHECK(before == 1.0);
    // Far behind the Earth there is a ring of the Sun around it.
    CHECK_THAT(sunlitFraction({-3.0e9, 0.0, 0.0}, sun), WithinAbs(1.0 - std::pow(6371000.0 / 3.0e9 / (6.957e8 / 1.526e11), 2), 1.0e-3));

    // In one hour the satellite moves by a t^2 / 2 away from the Sun.
    const SkyTime    epoch({2024, 3, 15, 0, 0, 0.0}, TimeScale::UTC);
    const auto       earth = earthFor(epoch, epoch.plusSeconds(HOUR));
    const Eigen::Vector3d away = -earth->sun(epoch).normalized();
    const OrbitState s = stateFromElements({4.2164e7, 0.0, 0.1, 0.0, 0.0, 1.0});
    const auto       end = [&](double light) {
        return integrated(epoch, s, {0, false, false, false, false, light}, HOUR).at(epoch.plusSeconds(HOUR)).position;
    };
    const Eigen::Vector3d moved = end(2.0) - end(0.0);
    const double          ratio = 1.495978707e11 / earth->sun(epoch).norm();
    const double          path  = 0.5 * 2.0 * 1361.0 / 299792458.0 * ratio * ratio * HOUR * HOUR;
    CHECK_THAT(moved.norm() / path, WithinAbs(1.0, 0.01));
    CHECK_THAT(moved.normalized().dot(away), WithinAbs(1.0, 1.0e-3));

    // Steps over the edge of the shadow do not spoil the integration: there and back again.
    const OrbitForces light{2, true, false, false, false, 0.02};
    const OrbitState  gps  = stateFromElements({2.656e7, 0.01, 0.1, 0.0, 0.0, 0.0});
    const SkyTime     late = epoch.plusSeconds(DAY);
    const OrbitState  back = integrated(late, integrated(epoch, gps, light, DAY).at(late), light, -DAY).at(epoch);
    CHECK(apart(back, gps) < 0.1);
}

TEST_CASE("Velocity from two positions", "[geodesy][orbit]")
{
    const SkyTime epoch({2024, 3, 15, 0, 0, 0.0}, TimeScale::UTC);
    for (const double e : {0.0, 0.01, 0.7}) {
        const OrbitElements  el{8.0e6 / (1.0 - e), e, 1.1, 0.5, 4.7, 0.3};
        const OrbitState     s = stateFromElements(el);
        const KeplerianOrbit orbit(epoch, s);
        for (const double part : {0.001, 0.02, 0.1, 0.3}) {
            const double dt = part * orbitPeriod(el);
            CAPTURE(e, part);
            REQUIRE((velocityBetween(s.position, orbit.at(epoch.plusSeconds(dt)).position, dt) - s.velocity).norm() < 1.0e-4);
        }
    }
    CHECK_THROWS_AS(velocityBetween({7.0e6, 0.0, 0.0}, {7.0e6, 0.0, 0.0}, 60.0), AlgorithmException);
    CHECK_THROWS_AS(velocityBetween({7.0e6, 0.0, 0.0}, {0.0, 7.0e6, 0.0}, -60.0), AlgorithmException);
}

TEST_CASE("Orbit from exact positions is the original one", "[geodesy][orbit]")
{
    const SkyTime epoch({2024, 3, 15, 0, 0, 0.0}, TimeScale::UTC);
    struct Case {
        OrbitElements elements;
        double        step;
        int           count;
        double        light;
    };
    // Navigation satellite, eccentric orbit with 12 hours, low orbit, geostationary one.
    const std::vector<Case> cases{{{2.656e7, 0.01, 0.96, 1.0, 0.5, 0.0}, 1800.0, 37, 0.02},
                                  {{2.6554e7, 0.72, 1.1, 1.0, 4.7, 2.0}, 1200.0, 50, 0.05},
                                  {{6.9e6, 0.001, 1.7, 1.0, 0.0, 0.0}, 600.0, 37, 0.0},
                                  {{4.2164e7, 0.0, 0.001, 0.0, 0.0, 0.0}, 3600.0, 25, 0.03}};
    for (const Case& c : cases) {
        const OrbitState  s    = stateFromElements(c.elements);
        const double      time = c.step * (c.count - 1);
        const auto        earth = earthFor(epoch, epoch.plusSeconds(time));
        const OrbitForces truth{4, true, true, true, true, c.light};
        const NumericalOrbit orbit(epoch, s, truth, earth, epoch, epoch.plusSeconds(time));
        OrbitFitOptions      options;
        options.forces           = truth;
        options.forces.sunlight  = 0.0;
        options.estimateSunlight = c.light > 0.0;
        const OrbitFit r = fitOrbit(observe(orbit, epoch, c.step, c.count, 0.0), options, earth);
        CAPTURE(c.elements.semiMajorAxis, r.rms);
        CHECK(apart(r.state, s) < 0.01);
        CHECK((r.state.velocity - s.velocity).norm() < 1.0e-5);
        CHECK_THAT(r.forces.sunlight, WithinAbs(c.light, 1.0e-5));
        CHECK(r.rms < 0.01);
    }
}

TEST_CASE("Accuracy of a determined orbit agrees with a simulation", "[geodesy][orbit]")
{
    const SkyTime        epoch({2024, 3, 15, 0, 0, 0.0}, TimeScale::UTC);
    const OrbitState     s     = stateFromElements({7.2e6, 0.01, 1.1, 1.0, 0.5, 0.0});
    const double         step  = 300.0;
    const int            count = 25;
    const SkyTime        last  = epoch.plusSeconds(step * (count - 1));
    const auto           earth = earthFor(epoch, last);
    const OrbitForces    forces{0, false, false, false, false, 0.0};
    const NumericalOrbit orbit(epoch, s, forces, earth, epoch, last);
    OrbitFitOptions      options;
    options.forces      = forces;
    options.aPosteriori = false;
    constexpr int   RUNS = 25;
    Eigen::MatrixXd covariance;
    double          squares = 0.0, sigma0 = 0.0;
    for (unsigned k = 0; k < RUNS; ++k) {
        const OrbitFit              r = fitOrbit(observe(orbit, epoch, step, count, 10.0, k + 1), options, earth);
        Eigen::Matrix<double, 6, 1> d;
        d << r.state.position - s.position, r.state.velocity - s.velocity;
        squares += d.dot(r.covariance.ldlt().solve(d)) / 6.0 / RUNS;
        sigma0 += r.sigma0 / RUNS;
        covariance = r.covariance;
    }
    // Mean of chi-square with 6 * 25 degrees of freedom divided by them: standard deviation 0.115.
    CHECK_THAT(squares, WithinAbs(1.0, 0.4));
    CHECK_THAT(sigma0, WithinAbs(1.0, 0.05));
    // The accuracy of the elements: the semi-major axis from the energy.
    const double a = elementsAccuracy(s, covariance).semiMajorAxis;
    Eigen::Matrix<double, 6, 1> g;
    g << s.position / std::pow(s.position.norm(), 3), s.velocity / EARTH_GM;
    g *= 2.0 * 7.2e6 * 7.2e6;
    CHECK_THAT(a, WithinAbs(std::sqrt(g.dot(covariance * g)), 1.0e-3 * a));
}

TEST_CASE("Gross errors in the positions are found", "[geodesy][orbit]")
{
    const SkyTime        epoch({2024, 3, 15, 0, 0, 0.0}, TimeScale::UTC);
    const SkyTime        last  = epoch.plusSeconds(12.0 * HOUR);
    const auto           earth = earthFor(epoch, last);
    const OrbitForces    forces{0, false, false, false, false, 0.0};
    const OrbitState     s = stateFromElements({2.656e7, 0.01, 0.96, 1.0, 0.5, 0.0});
    const NumericalOrbit orbit(epoch, s, forces, earth, epoch, last);
    auto                 positions = observe(orbit, epoch, 900.0, 49, 1.0);
    positions[0].position.x() += 50.0e3;        // also the first approximation has to live with it
    positions[20].position.z() += 12.0;
    OrbitFitOptions options;
    options.forces         = forces;
    options.removeOutliers = true;
    for (const bool aPosteriori : {true, false}) {
        options.aPosteriori = aPosteriori;
        const OrbitFit r    = fitOrbit(positions, options, earth);
        for (std::size_t i = 0; i < positions.size(); ++i) {
            CAPTURE(aPosteriori, i);
            REQUIRE(r.residuals[i].used == (i != 0 && i != 20));
            REQUIRE_FALSE(r.residuals[i].suspicious);
        }
        CHECK(apart(r.state, s) < 3.0);
    }
    options.removeOutliers = false;
    const OrbitFit r       = fitOrbit(positions, options, earth);
    CHECK(r.residuals[0].used);
    CHECK(r.residuals[0].suspicious);

    // Wrong data.
    CHECK_THROWS_AS(fitOrbit({positions.begin(), positions.begin() + 2}, options, earth), DataException);
    CHECK_THROWS_AS(fitOrbit(observe(orbit, epoch, 20000.0, 3, 0.0), options, earth), DataException);
    for (ObservedPosition& p : positions) p.position /= 1000.0;     // kilometres
    CHECK_THROWS_AS(fitOrbit(positions, options, earth), LOKIException);
}

TEST_CASE("Analyzer determines an orbit and compares the models", "[geodesy][orbit]")
{
    const auto dir = std::filesystem::temp_directory_path() / "loki_test_orbit_fit";
    std::filesystem::remove_all(dir);
    const SkyTime        epoch({2024, 3, 15, 0, 0, 0.0}, TimeScale::GPS);
    const SkyTime        last  = epoch.plusSeconds(12.0 * HOUR);
    const auto           earth = earthFor(epoch, last);
    const OrbitState     s     = stateFromElements({2.656e7, 0.01, 0.96, 1.0, 0.5, 0.0});
    const NumericalOrbit orbit(epoch, s, {2, true, true, true, true, 0.022}, earth, epoch, last);
    const auto           positions = observe(orbit, epoch, 900.0, 49, 0.5);
    const auto           table     = [&](const std::string& accuracy, bool fixed) {
        std::ostringstream text;
        text.precision(15);
        text << "OTHER;2024-03-15 00:00:00;7000000;0;0" << accuracy << "\n";
        for (auto p = positions.rbegin(); p != positions.rend(); ++p) {     // the order in the file is free
            const Eigen::Vector3d x = fixed ? Eigen::Vector3d(earth->toEarth(p->time) * p->position) : p->position;
            text << "A;" << p->time.text(TimeScale::GPS, 3) << ";" << x.x() << ";" << x.y() << ";" << x.z() << accuracy << "\n";
        }
        writeFile(dir / "INPUT" / "p.csv", text.str());
    };
    table(";0.5", true);
    OrbitAppConfig cfg = appConfig(R"({"task": "fit", "file": "p.csv", "satellite": "A", "epoch_scale": "gps", "frame": "ecef",
        "time_zone": "UTC", "forces": {"gravity_degree": 2}, "fit": {"variance": "a_priori"}})", dir);
    const DeterminedOrbit r = OrbitAnalyzer(cfg).runFit(loadPositions(cfg));
    CHECK(r.input.knownAccuracy);
    CHECK(apart(r.fit.state, s) < 1.0);
    CHECK_THAT(r.fit.forces.sunlight, WithinAbs(0.022, 1.0e-3));
    CHECK_THAT(r.fit.sigma0, WithinAbs(1.0, 0.25));
    REQUIRE(r.models.size() == 6);
    CHECK(r.models[0].name == "ellipse");
    CHECK(r.models[0].rms > 1000.0);
    CHECK(r.models[1].rms < 0.2 * r.models[0].rms);
    CHECK(r.models[4].rms < 50.0);
    CHECK(r.models[5].rms < 1.5);
    CHECK(std::filesystem::exists(dir / "CSV" / "orbit_p_A_fit.csv"));
    CHECK(std::filesystem::exists(dir / "PROTOCOLS" / "orbit_p_A_fit_protocol.txt"));

    // The same in the inertial system and without the accuracy.
    table("", false);
    cfg.orbit.frame       = "gcrs";
    const PositionInput g = loadPositions(cfg);
    CHECK_FALSE(g.knownAccuracy);
    CHECK((g.positions[7].position - r.input.positions[7].position).norm() < 1.0e-5);

    writeFile(dir / "INPUT" / "p.csv", "A;2024-03-15 00:00:00;7000000;0;0;1\nA;2024-03-15 00:01:00;7000000;1;0\n");
    CHECK_THROWS_AS(loadPositions(cfg), DataException);
    writeFile(dir / "INPUT" / "p.csv", "A;2024-03-15 00:00:00;7000000;0;0;-1\n");
    CHECK_THROWS_AS(loadPositions(cfg), ParseException);
    writeFile(dir / "INPUT" / "p.csv", "A;2024-03-15 00:00:00;7000000;0\n");
    CHECK_THROWS_AS(loadPositions(cfg), ParseException);
    cfg.orbit.satellite = "B";
    CHECK_THROWS_AS(loadPositions(cfg), LOKIException);
    std::filesystem::remove_all(dir);
}

TEST_CASE("Config of loki_orbit is checked", "[geodesy][orbit]")
{
    const auto parse = [](const std::string& text) { return OrbitConfigLoader::parse(nlohmann::json::parse(text)); };
    CHECK(parse(R"({"file": "a"})").task == "orbit");
    for (const char* wrong : {R"({})", R"({"file": "a", "task": "x"})", R"({"file": "a", "source": "x"})",
                              R"({"file": "a", "forces": {"gravity_degree": 21}})",
                              R"({"file": "a", "interval": {"hours": 0}})",
                              R"({"file": "a", "interval": {"step_minutes": -1}})",
                              R"({"file": "a", "time_zone": "Mars"})", R"({"file": "a", "site": {"lat": 91}})",
                              R"({"file": "a", "min_elevation_deg": 90})",
                              R"({"file": "a", "forces": {"sunlight_m2_kg": -1}})",
                              R"({"file": "a", "fit": {"variance": "x"}})", R"({"file": "a", "fit": {"outliers": "x"}})",
                              R"({"file": "a", "fit": {"significance": 0}})"}) {
        CAPTURE(wrong);
        CHECK_THROWS_AS(parse(wrong), ConfigException);
    }
}
