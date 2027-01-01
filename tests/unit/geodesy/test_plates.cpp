#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <loki/core/exceptions.hpp>
#include <loki/geodesy/coordTransform.hpp>
#include <loki/geodesy/deformationConfigLoader.hpp>
#include <loki/geodesy/plateAnalyzer.hpp>
#include <loki/math/ellipsoid.hpp>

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
using Catch::Matchers::ContainsSubstring;
using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinRel;

namespace {

constexpr double RAD = std::numbers::pi / 180.0;
constexpr double MAS = RAD / 3600.0 / 1000.0;

/// Velocity by turning the point itself, independent of the design matrix of the library [mm/yr].
Eigen::Vector2d turned(const Eigen::Vector3d& omega, const Eigen::Vector3d& origin, double lat, double lon)
{
    constexpr double      YEARS = 1000.0;
    const auto            ell   = loki::math::makeEllipsoid(loki::math::EllipsoidModel::GRS80);
    const EcefPoint       p     = geod2ecef({lat, lon, 0.0}, ell);
    const Eigen::Vector3d x(p.x, p.y, p.z);
    const auto            at = [&](double t) -> Eigen::Vector3d {
        return Eigen::AngleAxisd(omega.norm() * MAS * t, omega.normalized()) * x + origin * 1.0e-3 * t;
    };
    const Eigen::Vector3d v = (at(YEARS) - at(-YEARS)) / (2.0 * YEARS) * 1000.0;
    return (ecefEnuRotMat(lat, lon) * v).head<2>();
}

const Eigen::Vector3d EUROPE(-0.085, -0.519, 0.753), PACIFIC(-0.404, 1.021, -2.154), NOTHING(0.0, 0.0, 0.0);

/// Stations on two plates without errors, one of them has no velocity.
std::vector<PlateStation> exact(const Eigen::Vector3d& origin = NOTHING)
{
    std::vector<PlateStation> out;
    const auto add = [&](const char* name, double lat, double lon, std::size_t plate) {
        PlateStation s{name, lat, lon, plate, {}, Eigen::Matrix2d::Zero(), false};
        s.velocity   = turned(plate == 0 ? EUROPE : PACIFIC, origin, lat, lon);
        s.covariance << 0.04, 0.01, 0.01, 0.09;
        out.push_back(s);
    };
    add("A", 48, 17, 0); add("B", 60, 25, 0); add("C", 52, 0, 0); add("D", 45, 40, 0); add("E", 55, 80, 0);
    add("F", 20, -156, 1); add("G", -15, -170, 1); add("H", 8, 170, 1); add("I", -20, -150, 1);
    return out;
}

const std::vector<std::string> NAMES{"EU", "PA"};

} // namespace

TEST_CASE("Plates: rotations are found from velocities", "[geodesy][plates]")
{
    std::vector<PlateStation> stations = exact();
    stations[0].velocity.reset();
    const PlateMotion m = estimatePlateMotion(stations, NAMES, {false, false, false, 0.01});
    CHECK(m.dof == 10);
    for (Eigen::Index i = 0; i < 3; ++i) {
        CHECK_THAT(m.plates[0].omega(i), WithinAbs(EUROPE(i), 1.0e-9));
        CHECK_THAT(m.plates[1].omega(i), WithinAbs(PACIFIC(i), 1.0e-9));
    }
    // A place without a velocity moves by the model.
    CHECK(m.stations[0].fit == PlateFit::MODEL_ONLY);
    CHECK((m.stations[0].model - turned(EUROPE, NOTHING, 48, 17)).norm() < 1.0e-8);
    CHECK(m.stations[1].fit == PlateFit::GOOD);

    // Altamimi et al. 2023: |omega| of Eurasia is 0.255 deg/Myr.
    CHECK_THAT(m.plates[0].pole.rate, WithinAbs(0.255, 5.0e-4));
    // Nothing moves at the pole.
    const EulerPole& pole = m.plates[0].pole;
    const double     f    = 1.0 / 298.257222101;
    const double     lat  = std::atan(std::tan(pole.latDeg * RAD) / ((1.0 - f) * (1.0 - f))) / RAD;
    CHECK(turned(EUROPE, NOTHING, lat, pole.lonDeg).norm() < 1.0e-6);

    const PlateRotation r = relativeRotation(m, 1, 0);
    CHECK((r.omega - (PACIFIC - EUROPE)).norm() < 1.0e-9);
    CHECK(r.pValue < 1.0e-6);
}

TEST_CASE("Plates: the origin of the frame is separated from the rotations", "[geodesy][plates]")
{
    const Eigen::Vector3d origin(0.37, 0.35, 0.74);
    const PlateMotion     m = estimatePlateMotion(exact(origin), NAMES, {true, false, false, 0.01});
    CHECK((m.originRate - origin).norm() < 1.0e-7);
    CHECK((m.plates[0].omega - EUROPE).norm() < 1.0e-8);

    // Two stations of one plate cannot do it.
    std::vector<PlateStation> two = exact();
    two.resize(2);
    CHECK_THROWS_AS(estimatePlateMotion(two, {"EU"}, {true, false, false, 0.01}), DataException);
}

TEST_CASE("Plates: accuracy agrees with a simulation", "[geodesy][plates]")
{
    constexpr int                    RUNS = 4000;
    std::vector<PlateStation>        stations = exact();
    const PlateSettings              settings{false, false, false, 0.01};
    const PlateMotion                m = estimatePlateMotion(stations, NAMES, settings);
    const PlateRotation              r = relativeRotation(m, 1, 0);
    const Eigen::Matrix2d            l = stations[0].covariance.llt().matrixL();
    const std::vector<PlateStation>  truth = stations;
    std::mt19937                     generator(7);
    std::normal_distribution<double> normal;
    Eigen::Matrix3d                  sum = Eigen::Matrix3d::Zero();     // north, east of the pole, rate
    int                              marked = 0;
    for (int k = 0; k < RUNS; ++k) {
        for (std::size_t i = 0; i < stations.size(); ++i) {
            const Eigen::Vector2d noise(normal(generator), normal(generator));
            stations[i].velocity = *truth[i].velocity + l * noise;
        }
        const PlateMotion   s = estimatePlateMotion(stations, NAMES, settings);
        const PlateRotation q = relativeRotation(s, 1, 0);
        const Eigen::Vector3d d((q.pole.lonDeg - r.pole.lonDeg) * std::cos(r.pole.latDeg * RAD),
                                q.pole.latDeg - r.pole.latDeg, q.pole.rate - r.pole.rate);
        sum += d * d.transpose();
        for (const PlateVelocity& v : s.stations) marked += v.fit == PlateFit::DIFFERENT ? 1 : 0;
    }
    sum /= RUNS;
    CHECK_THAT(std::sqrt(sum(0, 0)), WithinRel(std::sqrt(r.pole.covariance(0, 0)), 0.05));
    CHECK_THAT(std::sqrt(sum(1, 1)), WithinRel(std::sqrt(r.pole.covariance(1, 1)), 0.05));
    CHECK_THAT(std::sqrt(sum(2, 2)), WithinRel(r.pole.sigmaRate, 0.05));
    CHECK_THAT(static_cast<double>(marked) / (RUNS * 9), WithinAbs(0.01, 0.002));
}

TEST_CASE("Plates: a station that moves differently is left out", "[geodesy][plates]")
{
    std::vector<PlateStation> stations = exact();
    std::mt19937                     generator(3);
    std::normal_distribution<double> noise(0.0, 0.1);
    for (PlateStation& s : stations) *s.velocity += Eigen::Vector2d(noise(generator), noise(generator));
    *stations[3].velocity += Eigen::Vector2d(3.0, -2.0);
    PlateSettings settings{false, true, false, 0.01};

    const PlateMotion reported = estimatePlateMotion(stations, NAMES, settings);
    CHECK(reported.stations[3].fit == PlateFit::DIFFERENT);
    settings.removeOutliers   = true;
    const PlateMotion removed = estimatePlateMotion(stations, NAMES, settings);
    CHECK(removed.removed == std::vector<std::size_t>{3});
    CHECK(removed.stations[3].fit == PlateFit::REMOVED);
    CHECK(removed.used == std::vector<std::size_t>{4, 4});
    CHECK((removed.stations[3].residual - Eigen::Vector2d(3.0, -2.0)).norm() < 0.6);

    // The test does not depend on whether the station is in the solution.
    CHECK_THAT(removed.stations[3].pValue, WithinRel(reported.stations[3].pValue, 1.0e-6));
    stations[3].excluded   = true;
    const PlateMotion own  = estimatePlateMotion(stations, NAMES, settings);
    CHECK(own.stations[3].fit == PlateFit::EXCLUDED);
    CHECK((own.plates[0].omega - removed.plates[0].omega).norm() < 1.0e-12);
}

TEST_CASE("Plates: too few stations", "[geodesy][plates]")
{
    std::vector<PlateStation> stations = exact();
    stations.resize(6);                                 // one station on the second plate
    const PlateSettings settings{false, true, true, 0.01};
    CHECK_THROWS_WITH(estimatePlateMotion(stations, NAMES, settings), ContainsSubstring("'PA'"));

    stations.resize(2);                                 // nothing checks two stations
    *stations[1].velocity += Eigen::Vector2d(5.0, 5.0);
    const PlateMotion m = estimatePlateMotion(stations, {"EU"}, settings);
    CHECK(m.dof == 1);
    CHECK(m.removed.empty());
    CHECK(m.stations[0].fit == PlateFit::UNCHECKED);

    stations[1].latDeg = stations[0].latDeg;            // both at one place
    stations[1].lonDeg = stations[0].lonDeg;
    CHECK_THROWS_AS(estimatePlateMotion(stations, {"EU"}, settings), DataException);
}

TEST_CASE("Plates: input file and settings", "[geodesy][plates]")
{
    const std::filesystem::path root = std::filesystem::temp_directory_path()
                                       / ("loki_plates_" + std::to_string(std::random_device{}()));
    std::filesystem::create_directories(root / "INPUT");
    const auto load = [&](const std::string& text, const nlohmann::json& plate = nlohmann::json::object()) {
        std::ofstream(root / "INPUT" / "s.csv") << text;
        nlohmann::json j{{"task", "plate"}, {"plate", plate}};
        j["plate"]["file"] = "s.csv";
        DeformationAppConfig cfg;
        cfg.workspace   = root;
        cfg.deformation = DeformationConfigLoader::parse(j);
        return loadPlates(cfg);
    };
    const PlateData d = load("# comment\nA;48;17;20;15;0.3;0.4;0.5;EU\nB;50;18;21;14;;;;EU\nC;51;19;;;;;;EU\n",
                             {{"added_sigma_mm", 1.0}, {"excluded_stations", {"B"}}});
    CHECK(d.plates == std::vector<std::string>{"EU"});
    CHECK_THAT(d.stations[0].covariance(0, 0), WithinRel(1.09, 1.0e-12));
    CHECK_THAT(d.stations[0].covariance(0, 1), WithinRel(0.06, 1.0e-12));
    CHECK_THAT(d.stations[1].covariance(1, 1), WithinRel(1.25, 1.0e-12));
    CHECK(d.stations[1].excluded);
    CHECK_FALSE(d.stations[2].velocity.has_value());
    CHECK(load("A;48;17;20;15\nB;50;18;21;14\n").plates.size() == 1);

    CHECK_THROWS_AS(load("A;48;17;20;15;;;;EU\nB;50;18;21;14\n"), DataException);
    CHECK_THROWS_AS(load("A;48;17;20;15\nA;50;18;21;14\n"), DataException);
    CHECK_THROWS_AS(load("A;48;17;20\n"), ParseException);
    CHECK_THROWS_AS(load("A;148;17;20;15\n"), ParseException);
    CHECK_THROWS_AS(load("A;48;17;20;15\n", {{"excluded_stations", {"X"}}}), ConfigException);
    CHECK_THROWS_AS(load("A;48;17;20;15\n", {{"outliers", "maybe"}}), ConfigException);
    std::filesystem::remove_all(root);
}
