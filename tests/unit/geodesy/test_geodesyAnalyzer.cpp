#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <loki/core/exceptions.hpp>
#include <loki/geodesy/geodesyAnalyzer.hpp>
#include <loki/geodesy/geodesyConfigLoader.hpp>
#include <loki/geodesy/propagationCheck.hpp>
#include <loki/io/geodesyLoader.hpp>

#include <nlohmann/json.hpp>

#include <cmath>
#include <filesystem>
#include <fstream>
#include <numbers>
#include <random>
#include <string>

using namespace loki;
using namespace loki::geodesy;
using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinRel;

namespace {

constexpr double DEG       = std::numbers::pi / 180.0;
constexpr double DEG_IN_AS = 3600.0;

GeodesyAppConfig config(const std::string& task, const std::string& method = "karney")
{
    GeodesyAppConfig cfg;
    cfg.geodesy.task              = task;
    cfg.geodesy.distanceMethod    = method;
    cfg.geodesy.input.coordSystem = "geod";
    cfg.geodesy.angleUnit         = "length";
    return cfg;
}

Eigen::Matrix3d covariance(double sn, double se, double r)
{
    Eigen::Matrix3d c = Eigen::Matrix3d::Zero();
    c(0, 0) = sn * sn;
    c(1, 1) = se * se;
    c(0, 1) = c(1, 0) = r * sn * se;
    c(2, 2) = 1.0;
    return c;
}

/// Loads a file with the given text.
io::GeodesyLoadResult load(const std::string& text, int measurements,
                           const std::string& format = "covariance")
{
    // Tests may run at the same time, each needs its own file.
    const auto path = std::filesystem::temp_directory_path()
                    / ("loki_test_geodesy_" + std::to_string(std::random_device{}()) + ".csv");
    { std::ofstream(path) << text; }
    GeodesyInputConfig input;
    input.file               = path.string();
    input.coordSystem        = "geod";
    input.accuracyFormat     = format;
    input.measurementColumns = measurements;
    const auto result = io::GeodesyLoader(AppConfig{}, input).load();
    std::filesystem::remove(path);
    return result;
}

double standardDeviation(const std::vector<double>& v)
{
    double mean = 0.0, sum = 0.0;
    for (const double x : v) mean += x / static_cast<double>(v.size());
    for (const double x : v) sum += (x - mean) * (x - mean);
    return std::sqrt(sum / static_cast<double>(v.size() - 1));
}

} // namespace

TEST_CASE("Inverse problem: propagated accuracy agrees with a simulation",
          "[geodesy][accuracy]")
{
    io::GeodesyLoadResult data;
    data.positions   = {Eigen::Vector3d(48.15, 17.1, 0.0), Eigen::Vector3d(48.151, 17.103, 0.0)};
    data.covariances = {covariance(0.02, 0.01, 0.5), covariance(0.015, 0.03, -0.3)};
    const GeodesyAnalyzer analyzer(config("inverse"));
    const auto            line = analyzer.compute(data).lines.at(0);

    const auto ell = loki::math::makeEllipsoid("WGS84");
    std::mt19937                     random(7);
    std::normal_distribution<double> normal;
    std::vector<double>              s, fwd, rev;
    std::vector<Eigen::MatrixXd>     factor;
    for (const auto& c : data.covariances) factor.push_back(covarianceFactor(c));
    for (int i = 0; i < 40000; ++i) {
        Eigen::Vector3d p[2];
        for (std::size_t k = 0; k < 2; ++k) {
            const Eigen::Vector3d z(normal(random), normal(random), normal(random));
            const Eigen::Vector3d m = metresPerUnit(InputCoordSystem::GEOD, data.positions[k], ell);
            p[k] = data.positions[k] + (factor[k] * z).cwiseQuotient(m);
        }
        const auto g = geodesicInverse(p[0](0), p[0](1), p[1](0), p[1](1), ell);
        s.push_back(g.distance);
        fwd.push_back(g.azimuthFwd);
        rev.push_back(g.azimuthRev);
    }
    // Relative error of a simulated standard deviation is 1 / sqrt(2 n) = 0.35 %.
    CHECK_THAT(line.sigmaDistance,   WithinRel(standardDeviation(s), 0.015));
    CHECK_THAT(line.sigmaAzimuthFwd, WithinRel(standardDeviation(fwd), 0.015));
    CHECK_THAT(line.sigmaAzimuthRev, WithinRel(standardDeviation(rev), 0.015));
}

TEST_CASE("Direct problem: error ellipse of a measured line", "[geodesy][accuracy]")
{
    // An exact start: the ellipse has the axes sigma_s along the line, s * sigma_az across it.
    const auto data = load("48.15;17.1;150;30;1000;5;0.005\n", 2);
    auto       cfg  = config("direct");
    cfg.geodesy.confidenceLevel = 1.0 - std::exp(-0.5);          // 1 sigma ellipse
    const auto end = GeodesyAnalyzer(cfg).compute(data).ends.at(0);
    CHECK_THAT(end.ellipseA, WithinRel(1000.0 * 5.0 / DEG_IN_AS * DEG, 1.0e-6));
    CHECK_THAT(end.ellipseB, WithinRel(0.005, 1.0e-6));
    CHECK_THAT(end.ellipseAzimuthDeg, WithinAbs(120.0, 0.01));

    // The accuracy of the start is added.
    auto more = data;
    more.covariances = {covariance(0.03, 0.03, 0.0)};
    const auto both = GeodesyAnalyzer(cfg).compute(more).ends.at(0);
    CHECK_THAT(both.ellipseB, WithinRel(std::hypot(0.005, 0.03), 1.0e-4));
}

TEST_CASE("Direct problem returns to the points of the inverse one", "[geodesy]")
{
    for (const std::string method : {"karney", "haversine"}) {
        io::GeodesyLoadResult data;
        data.positions = {Eigen::Vector3d(48.15, 17.1, 100.0), Eigen::Vector3d(49.0, 21.25, 200.0)};
        const auto inverse = GeodesyAnalyzer(config("inverse", method)).compute(data);
        CHECK_FALSE(inverse.hasAccuracy);
        const auto& g = inverse.lines.at(0).geodesic;

        data.positions.pop_back();
        data.measurements = {Eigen::Vector2d(g.azimuthFwd, g.distance)};
        const auto end = GeodesyAnalyzer(config("direct", method)).compute(data).ends.at(0).end;
        CHECK_THAT(end.lat2, WithinAbs(49.0, 1.0e-11));
        CHECK_THAT(end.lon2, WithinAbs(21.25, 1.0e-11));
    }
}

TEST_CASE("Lines without an accuracy are NaN, not an error", "[geodesy][accuracy]")
{
    io::GeodesyLoadResult data;
    data.positions   = {Eigen::Vector3d(48.0, 17.0, 0.0), Eigen::Vector3d(48.0, 17.0, 0.0),
                        Eigen::Vector3d(48.1, 17.0, 0.0)};
    data.covariances = {covariance(0.01, 0.01, 0.0), covariance(0.01, 0.01, 0.0),
                        covariance(0.01, 0.01, 0.0)};
    const auto lines = GeodesyAnalyzer(config("inverse")).compute(data).lines;
    CHECK(std::isnan(lines.at(0).sigmaDistance));
    CHECK_THAT(lines.at(1).sigmaDistance, WithinRel(0.01 * std::sqrt(2.0), 1.0e-3));
}

TEST_CASE("GeodesyLoader reads measured values", "[geodesy][loader]")
{
    SECTION("only the values") {
        const auto r = load("48;17;150;30;1000\n49;18;0;45;2000\n", 2);
        REQUIRE(r.measurements.size() == 2);
        CHECK(r.measurements[1](1) == 2000.0);
        CHECK(r.measurementSigmas.empty());
        CHECK(r.covariances.empty());
    }
    SECTION("sigmas and the covariance of the point") {
        const auto r = load("48;17;150;30;1000;5;0.01;1;2;3;4;5;6\n", 2);
        CHECK(r.measurementSigmas.at(0)(0) == 5.0);
        CHECK(r.covariances.at(0)(0, 0) == 1.0);
        CHECK(r.covariances.at(0)(1, 1) == 4.0);
        CHECK(r.covariances.at(0)(2, 2) == 6.0);
    }
    SECTION("sigmas and correlations of the point") {
        const auto r = load("48;17;150;30;1000;5;0.01;1;2;3;0;0;0.5\n", 2, "sigma_correlation");
        CHECK(r.covariances.at(0)(1, 2) == 3.0);
    }
    SECTION("files without measured values are read as before") {
        const auto r = load("48;17;150;1;2;3;4;5;6\n", 0);
        CHECK(r.measurements.empty());
        CHECK(r.covariances.at(0)(0, 1) == 2.0);
    }
    SECTION("errors") {
        CHECK_THROWS_AS(load("48;17;150;30\n", 2), ParseException);
        CHECK_THROWS_AS(load("48;17;150;30;1000;5;0.01\n48;17;150;30;1000\n", 2), ParseException);
        CHECK_THROWS_AS(load("48;17;150;30;1000;5;-0.01\n", 2), ParseException);
    }
}

TEST_CASE("GeodesyConfigLoader: tasks and older names", "[geodesy][config]")
{
    nlohmann::json j = {{"input", {{"file", "a.csv"}, {"coord_system", "geod"}}}};
    CHECK(GeodesyConfigLoader::parse(j).task == "inverse");
    CHECK(GeodesyConfigLoader::parse(j).distanceMethod == "karney");

    j["task"]            = "distance";
    j["distance_method"] = "vincenty";
    CHECK(GeodesyConfigLoader::parse(j).task == "inverse");
    CHECK(GeodesyConfigLoader::parse(j).distanceMethod == "karney");

    j["task"] = "direct";
    CHECK(GeodesyConfigLoader::parse(j).input.measurementColumns == 2);
    j["input"]["state_size"] = 6;
    CHECK_THROWS_AS(GeodesyConfigLoader::parse(j), ConfigException);
    j["task"] = "transform";
    CHECK_THROWS_AS(GeodesyConfigLoader::parse(j), ConfigException);
}
