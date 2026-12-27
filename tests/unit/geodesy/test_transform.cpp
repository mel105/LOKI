#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <loki/core/exceptions.hpp>
#include <loki/geodesy/geodesyConfigLoader.hpp>
#include <loki/geodesy/transformAnalyzer.hpp>
#include <loki/geodesy/transformConfigLoader.hpp>

#include <nlohmann/json.hpp>

#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

using namespace loki::geodesy;
using Catch::Matchers::ContainsSubstring;
using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinRel;
using loki::math::makeEllipsoid;

namespace {

const std::vector<std::string> SYSTEMS{"ecef", "geod", "sphere", "enu", "utm", "laea", "lcc",
                                       "jtsk"};
const GeodPoint                ORIGIN{49.0, 16.0, 250.0};

loki::TransformAppConfig config(const std::string& in, const std::string& out)
{
    loki::TransformAppConfig cfg;
    cfg.transform.input.coordSystem = in;
    cfg.transform.outputSystem      = out;
    cfg.transform.utm.zone          = 33;
    cfg.transform.jtsk.realisation  = "cz";
    cfg.transform.enuOrigin         = {ORIGIN.lat, ORIGIN.lon, ORIGIN.h};
    return cfg;
}

/// ECEF point about 8 km from the origin with correlated errors of 3, 2 and 5 cm.
loki::io::GeodesyLoadResult ecefPoint()
{
    const EcefPoint p = geod2ecef({49.05, 16.08, 400.0}, makeEllipsoid("WGS84"));
    loki::io::GeodesyLoadResult r;
    r.positions.push_back(Eigen::Vector3d(p.x, p.y, p.z));
    Eigen::Matrix3d c;
    c << 9.0, 1.8, 6.0,
         1.8, 4.0, -2.0,
         6.0, -2.0, 25.0;
    r.covariances.push_back(c * 1.0e-4);
    return r;
}

/// The same point and accuracy expressed in another system.
loki::io::GeodesyLoadResult pointIn(const std::string& system)
{
    loki::io::GeodesyLoadResult r = ecefPoint();
    const TransformResult       t = TransformAnalyzer(config("ecef", system)).convert(r);
    r.positions[0]   = t.points[0].outputPosition;
    r.covariances[0] = t.points[0].outputCovariance;
    return r;
}

} // namespace

TEST_CASE("transform: propagated accuracy agrees with the simulation", "[geodesy][transform]")
{
    for (const std::string& in : SYSTEMS) {
        for (const std::string& out : SYSTEMS) {
            INFO(in << " -> " << out);
            const TransformResult r = TransformAnalyzer(config(in, out)).convert(pointIn(in));
            REQUIRE(r.points.size() == 1);
            CHECK(r.hasAccuracy);
            CHECK(r.checksFailed == 0);
            CHECK(r.points[0].ellipse.has_value() == (out != "ecef"));
        }
    }
}

TEST_CASE("transform: ENU covariance is the rotated ECEF covariance", "[geodesy][transform]")
{
    const auto in = ecefPoint();
    const auto r  = TransformAnalyzer(config("ecef", "enu")).convert(in);
    const Eigen::Matrix3d R = ecefEnuRotMat(ORIGIN.lat, ORIGIN.lon);
    const Eigen::Matrix3d expected = R * in.covariances[0] * R.transpose();
    CHECK((r.points[0].outputCovarianceM - expected).cwiseAbs().maxCoeff() < 1.0e-15);
}

TEST_CASE("transform: ellipse has the same size and azimuth in GEOD and ENU", "[geodesy][transform]")
{
    // At the ENU origin itself both systems have the same axes.
    loki::io::GeodesyLoadResult in;
    in.positions.push_back(Eigen::Vector3d(0.0, 0.0, 0.0));
    Eigen::Matrix3d c = Eigen::Matrix3d::Zero();
    c(0, 0) = 9.0e-4;  c(0, 1) = c(1, 0) = 3.0e-4;  c(1, 1) = 4.0e-4;  c(2, 2) = 1.0e-4;
    in.covariances.push_back(c);

    const auto enu  = TransformAnalyzer(config("enu", "enu")).convert(in).points[0].ellipse;
    const auto geod = TransformAnalyzer(config("enu", "geod")).convert(in).points[0].ellipse;
    REQUIRE(enu);
    REQUIRE(geod);
    CHECK_THAT(geod->a, WithinRel(enu->a, 1.0e-6));
    CHECK_THAT(geod->b, WithinRel(enu->b, 1.0e-6));
    CHECK_THAT(geod->azimuthDeg, WithinAbs(enu->azimuthDeg, 1.0e-4));
    // 0.5 * atan2(2*3, 9-4) = 25.0972 deg from east, i.e. azimuth 64.9028 deg.
    CHECK_THAT(enu->azimuthDeg, WithinAbs(64.9028, 1.0e-3));
}

TEST_CASE("transform: wrong covariance is recognised", "[geodesy][transform]")
{
    // Errors of a thousand kilometres: the linearised formulas cannot hold.
    auto in = ecefPoint();
    in.covariances[0] = Eigen::Matrix3d::Identity() * 1.0e12;
    CHECK(TransformAnalyzer(config("ecef", "geod")).convert(in).checksFailed == 1);

    in.covariances[0](0, 1) = 2.0e12;
    CHECK_THROWS_WITH(TransformAnalyzer(config("ecef", "geod")).convert(in),
                      ContainsSubstring("Point 1") && ContainsSubstring("positive semi-definite"));
}

TEST_CASE("transform: singular covariance is accepted", "[geodesy][transform]")
{
    auto in = ecefPoint();
    in.covariances[0].setZero();
    in.covariances[0](0, 0) = 1.0e-4;
    const auto r = TransformAnalyzer(config("ecef", "enu")).convert(in);
    CHECK(r.checksFailed == 0);
    CHECK_THAT(r.points[0].outputCovarianceM.trace(), WithinRel(1.0e-4, 1.0e-9));

    in.covariances[0].setZero();
    CHECK(TransformAnalyzer(config("ecef", "geod")).convert(in).checksFailed == 0);
}

TEST_CASE("transform: units of the accuracy", "[geodesy][transform]")
{
    const auto  metres = ecefPoint();
    auto        in     = metres;
    auto        cfg    = config("ecef", "enu");
    const auto  expected = TransformAnalyzer(cfg).convert(metres).points[0].outputCovarianceM;

    in.covariances[0] = metres.covariances[0] * 1.0e6;
    cfg.transform.lengthUnit = "mm";
    const auto mm = TransformAnalyzer(cfg).convert(in).points[0].outputCovarianceM;
    CHECK((mm - expected).cwiseAbs().maxCoeff() < 1.0e-15);

    // Geodetic input: 1 cm in every direction, given as lengths, stays 1 cm.
    auto geod = pointIn("geod");
    geod.covariances[0].setIdentity();
    auto cfgG = config("geod", "geod");
    cfgG.transform.lengthUnit = "cm";
    cfgG.transform.angleUnit  = "length";
    const auto cm = TransformAnalyzer(cfgG).convert(geod).points[0].outputCovarianceM;
    CHECK((cm - Eigen::Matrix3d::Identity() * 1.0e-4).cwiseAbs().maxCoeff() < 1.0e-15);

    // One arc second of latitude is about 30.9 m.
    cfgG.transform.angleUnit = "arcsec";
    const auto sec = TransformAnalyzer(cfgG).convert(geod).points[0].outputCovarianceM;
    CHECK_THAT(std::sqrt(sec(0, 0)), WithinAbs(30.9, 0.05));
}

TEST_CASE("transform: simulation can be repeated and differs between points", "[geodesy][transform]")
{
    auto in = ecefPoint();
    in.positions.push_back(in.positions[0]);
    in.covariances.push_back(in.covariances[0]);
    const TransformAnalyzer analyzer(config("ecef", "enu"));
    const auto a = analyzer.convert(in);
    const auto b = analyzer.convert(in);
    CHECK(a.points[0].check->samples == b.points[0].check->samples);
    CHECK(a.points[0].check->samples != a.points[1].check->samples);
}

TEST_CASE("transform: false alarms are as rare as the significance level says", "[geodesy][transform]")
{
    const auto in  = ecefPoint();
    const auto ell = makeEllipsoid("WGS84");
    const CoordConverter c(InputCoordSystem::ECEF, InputCoordSystem::GEOD, ell, ORIGIN);
    constexpr int RUNS = 400;
    int covariance = 0;
    int shift      = 0;
    for (int i = 0; i < RUNS; ++i) {
        const PropagationCheck k = checkPropagation(c, in.positions[0], in.covariances[0], ell,
                                                    {200, 7, static_cast<std::uint32_t>(i)});
        covariance += k.covariancePValue < 0.1;
        shift      += k.shiftPValue < 0.1;
    }
    // Expected 40, standard deviation 6.
    CHECK(std::abs(covariance - 40) < 24);
    CHECK(std::abs(shift - 40) < 24);
}

TEST_CASE("transform: samples across the 180 deg meridian stay together", "[geodesy][transform]")
{
    loki::io::GeodesyLoadResult in;
    const EcefPoint p = geod2ecef({10.0, 180.0, 0.0}, makeEllipsoid("WGS84"));
    in.positions.push_back(Eigen::Vector3d(p.x, p.y, p.z));
    in.covariances.push_back(Eigen::Matrix3d::Identity() * 1.0e-4);
    const auto r = TransformAnalyzer(config("ecef", "geod")).convert(in);
    CHECK(r.checksFailed == 0);
    CHECK(r.points[0].check->samples.cwiseAbs().maxCoeff() < 0.1);
}

TEST_CASE("transform: position with velocity", "[geodesy][transform]")
{
    const auto single = ecefPoint();
    loki::io::GeodesyLoadResult in;
    Eigen::VectorXd state(6);
    state << single.positions[0], 10.0, -5.0, 2.0;
    in.positions.push_back(state);
    in.covariances.push_back(Eigen::MatrixXd::Identity(6, 6) * 1.0e-4);
    for (const std::string& out : SYSTEMS) {
        INFO(out);
        const auto r = TransformAnalyzer(config("ecef", out)).convert(in);
        CHECK(r.checksFailed == 0);
        CHECK(r.points[0].outputPosition.size() == 6);
    }
}

TEST_CASE("GeodesyLoader: standard deviations with correlations", "[geodesy][transform]")
{
    const auto path = std::filesystem::temp_directory_path() / "loki_test_sigma_correlation.csv";
    const auto load = [&](const std::string& row) {
        std::ofstream(path) << row << "\n";
        loki::GeodesyInputConfig in;
        in.file           = path.string();
        in.accuracyFormat = "sigma_correlation";
        return loki::io::GeodesyLoader(loki::AppConfig{}, in).load();
    };
    const auto r = load("1;2;3;10;20;30;0.5;-0.1;0.2");
    REQUIRE(r.covariances.size() == 1);
    Eigen::Matrix3d expected;
    expected << 100.0, 100.0, -30.0,
                100.0, 400.0, 120.0,
                -30.0, 120.0, 900.0;
    CHECK((r.covariances[0] - expected).cwiseAbs().maxCoeff() < 1.0e-12);
    CHECK_THROWS_AS(load("1;2;3;1000;30;50;800;30;200"), loki::ParseException);
    std::filesystem::remove(path);
}

TEST_CASE("Config: transform section is checked, moved tasks point to it", "[geodesy][transform]")
{
    using nlohmann::json;
    const json good = json::parse(R"({"output_system": "geod", "input": {"file": "a.csv"}})");
    CHECK(loki::TransformConfigLoader::parse(good).lengthUnit == "m");

    json unit = good;
    unit["input"]["length_unit"] = "km";
    CHECK_THROWS_WITH(loki::TransformConfigLoader::parse(unit), ContainsSubstring("m, cm, mm"));
    json enu = good;
    enu["output_system"] = "enu";
    CHECK_THROWS_WITH(loki::TransformConfigLoader::parse(enu), ContainsSubstring("enu_origin"));

    for (const std::string task : {"transform", "monte_carlo"}) {
        const json old{{"task", task}, {"input", {{"file", "a.csv"}}}};
        CHECK_THROWS_WITH(loki::GeodesyConfigLoader::parse(old), ContainsSubstring("loki_transform"));
    }
}

TEST_CASE("transform: every system converts back to the same point", "[geodesy][transform]")
{
    const loki::io::GeodesyLoadResult start = ecefPoint();
    for (const std::string& system : SYSTEMS) {
        INFO(system);
        const auto r = TransformAnalyzer(config(system, "ecef")).convert(pointIn(system)).points[0];
        CHECK((r.outputPosition - start.positions[0]).norm() < 1.0e-6);
        CHECK((r.outputCovariance - start.covariances[0]).cwiseAbs().maxCoeff() < 1.0e-12);
    }
}

TEST_CASE("transform: velocity in a map projection", "[geodesy][transform]")
{
    // The velocity must be the limit of the difference of two positions.
    loki::io::GeodesyLoadResult in;
    Eigen::VectorXd state(6);
    state << 48.15, 17.1, 200.0, 1.0e-6, 2.0e-6, 0.01;
    in.positions.push_back(state);
    state.head<3>() += state.tail<3>();
    in.positions.push_back(state);
    const auto r = TransformAnalyzer(config("geod", "utm")).convert(in);
    const Eigen::Vector3d moved =
        r.points[1].outputPosition.head<3>() - r.points[0].outputPosition.head<3>();
    CHECK((moved - r.points[0].outputPosition.tail<3>()).norm() < 1.0e-6);
}

TEST_CASE("transform: distortion only for a map, with the height factor", "[geodesy][transform]")
{
    loki::io::GeodesyLoadResult in;
    in.positions.push_back(Eigen::Vector3d(48.15, 17.1, 1000.0));
    CHECK_FALSE(TransformAnalyzer(config("geod", "enu")).convert(in).points[0].distortion);
    const auto d = TransformAnalyzer(config("geod", "utm")).convert(in).points[0].distortion;
    REQUIRE(d);
    const double radius = makeEllipsoid("WGS84").R(48.15 * std::acos(-1.0) / 180.0);
    CHECK_THAT(d->heightFactor, WithinAbs(radius / (radius + 1000.0), 1.0e-12));
}

TEST_CASE("transform: automatic UTM zone comes from the first point", "[geodesy][transform]")
{
    loki::io::GeodesyLoadResult in;
    in.positions.push_back(Eigen::Vector3d(-33.9, 151.2, 0.0));
    in.positions.push_back(Eigen::Vector3d(-33.9, 149.0, 0.0));
    auto cfg = config("geod", "utm");
    cfg.transform.utm.zone = 0;
    CHECK_THROWS_AS(TransformAnalyzer(cfg), loki::ConfigException);
    resolveUtmZone(cfg.transform, in);
    CHECK(cfg.transform.utm.zone == 56);
    CHECK(cfg.transform.utm.hemisphere == "south");

    cfg.transform.utm.zone = 55;                     // a given zone is kept
    resolveUtmZone(cfg.transform, in);
    CHECK(cfg.transform.utm.zone == 55);
}

TEST_CASE("transform: projection settings of the config", "[geodesy][transform]")
{
    using loki::TransformConfigLoader;
    nlohmann::json j = {{"output_system", "lcc"},
                        {"lcc", {{"lat_1", 48.0}, {"lat_2", 50.0}}},
                        {"input", {{"file", "a.csv"}, {"coord_system", "geod"}}}};
    const auto cfg = TransformConfigLoader::parse(j);
    CHECK(cfg.lcc.lat1 == 48.0);
    CHECK(cfg.lcc.lat2 == 50.0);
    CHECK(cfg.lcc.lon0 == 10.0);

    j["input"]["coord_system"] = "utm";
    CHECK_THROWS_WITH(TransformConfigLoader::parse(j), ContainsSubstring("utm.zone"));
    j["utm"] = {{"zone", 61}};
    CHECK_THROWS_WITH(TransformConfigLoader::parse(j), ContainsSubstring("1 - 60"));
    j["utm"] = {{"zone", 34}};
    CHECK(TransformConfigLoader::parse(j).utm.zone == 34);
}
