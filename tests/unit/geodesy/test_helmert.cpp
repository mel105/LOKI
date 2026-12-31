#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <loki/core/exceptions.hpp>
#include <loki/geodesy/helmertAnalyzer.hpp>
#include <loki/geodesy/helmertConfigLoader.hpp>
#include <loki/geodesy/helmertEstimation.hpp>
#include <loki/geodesy/referenceFrame.hpp>
#include <loki/io/geodesyLoader.hpp>

#include <nlohmann/json.hpp>

#include <array>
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
using Catch::Matchers::WithinRel;

namespace {

constexpr double ARCSEC = std::numbers::pi / 180.0 / 3600.0;
constexpr double SIGMA  = 0.01;

/// Points in a box around a centre, without errors.
std::vector<IdenticalPoint> network(int n, const Eigen::Vector3d& centre, double size,
                                    const LinearTransform& t, std::uint32_t seed = 3)
{
    std::mt19937                           rng(seed);
    std::uniform_real_distribution<double> box(-size, size);
    std::vector<IdenticalPoint>            points;
    for (int i = 0; i < n; ++i) {
        const double          x = box(rng), y = box(rng), z = box(rng);
        const Eigen::Vector3d p = centre + Eigen::Vector3d(x, y, z);
        points.push_back({"P" + std::to_string(i), p, t.apply(p),
                          SIGMA * SIGMA * Eigen::Matrix3d::Identity(),
                          4.0 * SIGMA * SIGMA * Eigen::Matrix3d::Identity()});
    }
    return points;
}

void addNoise(std::vector<IdenticalPoint>& points, std::mt19937& rng)
{
    std::normal_distribution<double> normal;
    for (IdenticalPoint& p : points) {
        for (int i = 0; i < 3; ++i) {
            p.source(i) += SIGMA * normal(rng);
            p.target(i) += 2.0 * SIGMA * normal(rng);
        }
    }
}

io::GeodesyLoadResult file(const std::vector<std::string>& names,
                           const std::vector<Eigen::Vector3d>& positions)
{
    io::GeodesyLoadResult f;
    f.filePath = "points.csv";
    f.names    = names;
    for (const Eigen::Vector3d& p : positions) f.positions.emplace_back(p);
    return f;
}

HelmertAppConfig config()
{
    HelmertAppConfig cfg;
    cfg.helmert.source.input.coordSystem = "ecef";
    cfg.helmert.target.input.coordSystem = "ecef";
    return cfg;
}

/// Transformation that changes nothing.
const LinearTransform NONE = similarity3d({0.0, 0.0, 0.0}, {0.0, 0.0, 0.0}, 0.0);

const Eigen::Vector3d EUROPE(3980000.0, 1350000.0, 4780000.0);

} // namespace

TEST_CASE("Helmert: exact points give the exact parameters", "[geodesy][helmert]")
{
    struct Case {
        Eigen::Vector3d translation, rotation;
        double          scale;
    };
    const std::vector<Case> cases{
        {{485.0, 169.5, 483.8}, {-7.8 * ARCSEC, -4.4 * ARCSEC, -4.1 * ARCSEC}, -3.0e-6},
        {{100.0, -200.0, 50.0}, {2.1, -1.2, -2.9}, 0.3},
        {{0.0, 0.0, 0.0}, {-3.1, 1.4, 0.2}, -0.5}};
    for (const Case& c : cases) {
        const LinearTransform t = similarity3d(c.translation, c.rotation, c.scale);
        for (const Eigen::Vector3d& centre : {Eigen::Vector3d(0.0, 0.0, 0.0), EUROPE}) {
            const auto            points = network(5, centre, 1.0e5, t);
            const HelmertEstimate e      = estimateHelmert(points, {});
            for (const IdenticalPoint& p : points) {
                CHECK_THAT((e.transform.apply(p.source) - p.target).norm(), WithinAbs(0.0, 1.0e-7));
            }
            CHECK_THAT((e.parameters.segment(3, 3) - c.rotation).norm(), WithinAbs(0.0, 1.0e-13));
            CHECK_THAT(e.parameters(6), WithinAbs(c.scale, 1.0e-13));
            CHECK_FALSE(e.mirrored);
            CHECK(e.dof == 8);
        }
    }
}

TEST_CASE("Helmert: published parameters of ITRF2020 to ETRF2000 are found",
          "[geodesy][helmert]")
{
    const FrameTransform frame(ReferenceFrame::ITRF2020, ReferenceFrame::ETRF2000, 2024.0, 2024.0);
    const AffineMap      map = frame.map(3);
    auto                 points = network(8, Eigen::Vector3d::Zero(), 6.0e6, NONE);
    for (IdenticalPoint& p : points) p.target = map.matrix * p.source + map.offset;
    const HelmertEstimate e = estimateHelmert(points, {});
    // The published matrix is linearised: I + scale + rotation.
    CHECK_THAT((e.transform.translation - CoordVector(map.offset)).norm(), WithinAbs(0.0, 1.0e-7));
    CHECK_THAT(e.parameters(6), WithinAbs(map.matrix(0, 0) - 1.0, 1.0e-13));
    CHECK_THAT(e.parameters(3), WithinAbs(map.matrix(2, 1), 1.0e-13));
    CHECK_THAT(e.parameters(4), WithinAbs(map.matrix(0, 2), 1.0e-13));
    CHECK_THAT(e.parameters(5), WithinAbs(map.matrix(1, 0), 1.0e-13));
}

TEST_CASE("Helmert: fixed parameters stay zero", "[geodesy][helmert]")
{
    // Only the rotation about Z and the shift in X and Y, a large angle.
    const LinearTransform t = similarity3d({30.0, -20.0, 0.0}, {0.0, 0.0, 2.7}, 0.0);
    HelmertSettings           s;
    s.estimated = {true, true, false, false, false, true, false};
    const HelmertEstimate e = estimateHelmert(network(3, Eigen::Vector3d::Zero(), 50.0, t), s);
    CHECK_THAT((e.transform.translation - t.translation).norm(), WithinAbs(0.0, 1.0e-11));
    CHECK_THAT(e.parameters(5), WithinAbs(2.7, 1.0e-13));
    CHECK(e.transform.translation.z() == 0.0);
    CHECK(e.parameters(3) == 0.0);
    CHECK(e.parameters(6) == 0.0);
    CHECK(e.covariance(2, 2) == 0.0);
    CHECK(e.covariance(3, 3) == 0.0);
    CHECK(e.covariance(5, 5) > 0.0);
    CHECK(e.dof == 6);
}

TEST_CASE("Helmert: accuracy and tests agree with a simulation", "[geodesy][helmert]")
{
    const LinearTransform t = similarity3d({10.0, 20.0, 30.0}, {0.5, -0.3, 1.8}, 1.0e-3);
    Eigen::VectorXd           truth(7);
    truth << 10.0, 20.0, 30.0, 0.5, -0.3, 1.8, 1.0e-3;
    const auto                exact = network(6, {400.0, 300.0, 100.0}, 100.0, t);
    const Eigen::Vector3d     extra(450.0, 250.0, 180.0);
    HelmertSettings           apriori;
    apriori.scaleBySigma0 = false;
    apriori.significance  = 0.05;
    HelmertSettings aposteriori = apriori;
    aposteriori.scaleBySigma0   = true;

    constexpr int     RUNS = 2000;
    std::mt19937      rng(11);
    Eigen::MatrixXd   sum      = Eigen::MatrixXd::Zero(7, 7);
    Eigen::Matrix3d   extraSum = Eigen::Matrix3d::Zero();
    double            sigma2 = 0.0;
    int               alarmsPriori = 0, alarmsPosteriori = 0;
    HelmertEstimate   e;
    for (int r = 0; r < RUNS; ++r) {
        auto points = exact;
        addNoise(points, rng);
        e = estimateHelmert(points, apriori);
        const Eigen::VectorXd d = e.parameters - truth;
        sum += d * d.transpose();
        const Eigen::Vector3d x = e.transform.apply(extra) - t.apply(extra);
        extraSum += x * x.transpose();
        sigma2 += e.sigma0 * e.sigma0;
        for (const auto& p : e.points) alarmsPriori += p.suspicious ? 1 : 0;
        for (const auto& p : estimateHelmert(points, aposteriori).points) {
            alarmsPosteriori += p.suspicious ? 1 : 0;
        }
    }
    // The standard deviation of a simulated variance is sqrt(2 / RUNS) = 3 %.
    for (int i = 0; i < 7; ++i) {
        CHECK_THAT(sum(i, i) / RUNS, WithinRel(e.covariance(i, i), 0.12));
    }
    const Eigen::Matrix3d extraCovariance = e.transformedCovariance(extra, Eigen::Matrix3d::Zero());
    CHECK_THAT(extraSum.trace() / RUNS, WithinRel(extraCovariance.trace(), 0.10));
    CHECK_THAT(sigma2 / RUNS, WithinAbs(1.0, 0.04));
    const double tests = 6.0 * RUNS;
    CHECK_THAT(alarmsPriori / tests, WithinAbs(0.05, 0.01));
    CHECK_THAT(alarmsPosteriori / tests, WithinAbs(0.05, 0.01));
}

TEST_CASE("Helmert: a gross error is found and left out", "[geodesy][helmert]")
{
    const LinearTransform t = similarity3d({485.0, 169.5, 483.8}, {-7.8 * ARCSEC, 0.0, 0.0}, -3.0e-6);
    auto                      points = network(10, EUROPE, 5.0e4, t);
    std::mt19937              rng(5);
    addNoise(points, rng);
    points[4].target.y() += 1.0;
    points[7].target.z() -= 0.6;

    HelmertSettings s;
    const HelmertEstimate reported = estimateHelmert(points, s);
    CHECK(reported.points[4].used);
    CHECK(reported.points[4].suspicious);

    s.removeOutliers = true;
    const HelmertEstimate e = estimateHelmert(points, s);
    for (std::size_t i = 0; i < points.size(); ++i) CHECK(e.points[i].used == (i != 4 && i != 7));
    CHECK(e.dof == 17);
    CHECK_THAT(e.points[4].residual.y(), WithinAbs(1.0, 0.15));
    CHECK(e.points[4].suspicious);
    CHECK(e.sigma0 < 1.6);
}

TEST_CASE("Helmert: wrong input is refused", "[geodesy][helmert]")
{
    const auto two = network(2, Eigen::Vector3d::Zero(), 100.0, NONE);
    CHECK_THROWS_AS(estimateHelmert(two, {}), DataException);
    CHECK_THROWS_AS(estimateHelmert({}, {}), DataException);

    // Points on a line do not determine the rotation about it.
    std::vector<IdenticalPoint> line;
    for (int i = 0; i < 5; ++i) {
        const Eigen::Vector3d p(10.0 * i, 20.0 * i, 5.0 * i);
        line.push_back({"L", p, p, Eigen::Matrix3d::Identity(), Eigen::Matrix3d::Identity()});
    }
    CHECK_THROWS_AS(estimateHelmert(line, {}), SingularMatrixException);

    auto exact = network(5, Eigen::Vector3d::Zero(), 100.0, NONE);
    exact[1].sourceCovariance.setZero();
    CHECK_NOTHROW(estimateHelmert(exact, {}));
    exact[1].targetCovariance.setZero();
    CHECK_THROWS_AS(estimateHelmert(exact, {}), DataException);
}

TEST_CASE("HelmertAnalyzer: points are paired by their names", "[geodesy][helmert]")
{
    const LinearTransform t = similarity3d({485.0, 169.5, 483.8}, {-7.8 * ARCSEC, 2.0 * ARCSEC, 0.0}, -3.0e-6);
    std::vector<Eigen::Vector3d> source;
    // Points on the Earth in central Europe.
    for (const auto& [lat, lon] : {std::pair{48.0, 17.0}, {49.0, 18.0}, {48.5, 21.0}, {49.2, 20.0},
                                   {48.2, 19.0}}) {
        const EcefPoint p = geod2ecef({lat, lon, 300.0}, math::makeEllipsoid("GRS80"));
        source.emplace_back(p.x, p.y, p.z);
    }
    std::vector<Eigen::Vector3d> target;
    for (const int i : {3, 1, 0, 2}) target.push_back(t.apply(source[static_cast<std::size_t>(i)]));
    target.emplace_back(1.0, 2.0, 3.0);
    const auto from = file({"A", "B", "C", "D", "E"}, source);
    const auto to   = file({"D", "B", "A", "C", "X"}, target);

    const HelmertResult r = HelmertAnalyzer(config()).estimate(from, to);
    CHECK_FALSE(r.knownAccuracy);
    CHECK(r.onEarth);
    CHECK(r.targetOnly == 1);
    REQUIRE(r.points.size() == 5);
    CHECK(r.estimate.points.size() == 4);
    CHECK_FALSE(r.points[4].residual);
    CHECK_THAT((r.points[4].transformed - t.apply(source[4])).norm(), WithinAbs(0.0, 1.0e-7));
    REQUIRE(r.points[4].covariance);
    CHECK_THAT(r.estimate.sigma0, WithinAbs(0.0, 1.0e-7));

    CHECK_THROWS_AS(HelmertAnalyzer(config()).estimate(file({"A", "A", "C", "D", "E"}, source), to),
                    DataException);
    CHECK_THROWS_AS(HelmertAnalyzer(config()).estimate(file({"1", "2", "3", "4", "5"}, source), to),
                    DataException);
}

TEST_CASE("GeodesyLoader: names of points", "[geodesy][helmert]")
{
    const auto path = std::filesystem::temp_directory_path()
                    / ("loki_test_helmert_" + std::to_string(std::random_device{}()) + ".csv");
    GeodesyInputConfig input;
    input.file       = path.string();
    input.pointNames = true;
    { std::ofstream(path) << "# name;X;Y;Z\n GOPE 1;1;2;3\r\n\"12\";4;5;6\n"; }
    const auto r = io::GeodesyLoader(AppConfig{}, input).load();
    CHECK(r.names == std::vector<std::string>{"GOPE 1", "12"});
    CHECK(r.positions[1].isApprox(Eigen::Vector3d(4.0, 5.0, 6.0)));
    { std::ofstream(path) << ";1;2;3\n"; }
    CHECK_THROWS_AS(io::GeodesyLoader(AppConfig{}, input).load(), ParseException);
    std::filesystem::remove(path);
}

TEST_CASE("HelmertConfigLoader: values are checked", "[geodesy][helmert]")
{
    nlohmann::json j = {{"source", {{"file", "a.csv"}}},
                        {"target", {{"file", "b.csv"}, {"coord_system", "geod"}}},
                        {"estimate", {{"scale", false}}}};
    const HelmertConfig c = HelmertConfigLoader::parse(j);
    CHECK(c.source.input.pointNames);
    CHECK(c.target.input.coordSystem == "geod");
    CHECK(c.estimated == std::array{true, true, true, true, true, true, false});
    for (const auto& [key, value] : {std::pair{"rotation_convention", "left"}, {"variance", "x"},
                                     {"outliers", "x"}}) {
        auto wrong = j;
        wrong[key] = value;
        CHECK_THROWS_AS(HelmertConfigLoader::parse(wrong), ConfigException);
    }
    auto wrong = j;
    wrong["significance"] = 1.0;
    CHECK_THROWS_AS(HelmertConfigLoader::parse(wrong), ConfigException);
    wrong = j;
    wrong["source"]["coord_system"] = "utm";
    CHECK_THROWS_AS(HelmertConfigLoader::parse(wrong), ConfigException);
    wrong = j;
    wrong.erase("target");
    CHECK_THROWS_AS(HelmertConfigLoader::parse(wrong), ConfigException);
}

// -----------------------------------------------------------------------------
//  Plane models
// -----------------------------------------------------------------------------

namespace {

std::vector<IdenticalPoint> plan(int n, const Eigen::Vector2d& centre, double size,
                                 const LinearTransform& t)
{
    std::mt19937                           rng(8);
    std::uniform_real_distribution<double> box(-size, size);
    std::vector<IdenticalPoint>            points;
    for (int i = 0; i < n; ++i) {
        const double          x = box(rng), y = box(rng);
        const Eigen::Vector2d p = centre + Eigen::Vector2d(x, y);
        points.push_back({"P" + std::to_string(i), p, t.apply(p),
                          SIGMA * SIGMA * Eigen::Matrix2d::Identity(),
                          4.0 * SIGMA * SIGMA * Eigen::Matrix2d::Identity()});
    }
    return points;
}

HelmertSettings plane(TransformModel model)
{
    HelmertSettings s;
    s.model = model;
    return s;
}

} // namespace

TEST_CASE("Helmert 2D: exact points give the exact parameters", "[geodesy][helmert]")
{
    const Eigen::Vector2d jtsk(480000.0, 1230000.0);
    for (const double rotation : {0.0, 0.7, 2.9, -3.1}) {
        const auto t = similarity2d({450000.0, 1200000.0}, rotation, -1.0e-4);
        const auto e = estimateHelmert(plan(4, jtsk, 500.0, t), plane(TransformModel::SIMILARITY_2D));
        CHECK_THAT(e.parameters(2), WithinAbs(rotation, 1.0e-12));
        CHECK_THAT(e.parameters(3), WithinAbs(-1.0e-4, 1.0e-12));
        CHECK(e.dof == 4);
        CHECK_FALSE(e.mirrored);

        const auto c = similarity2d({450000.0, 1200000.0}, rotation, 0.0);
        const auto f = estimateHelmert(plan(4, jtsk, 500.0, c), plane(TransformModel::CONGRUENT_2D));
        CHECK_THAT(f.parameters(2), WithinAbs(rotation, 1.0e-12));
        CHECK(f.dof == 5);
    }
    LinearTransform a = similarity2d({450000.0, 1200000.0}, 0.0, 0.0);
    a.matrix << -0.9, 0.3, 0.2, 1.1;              // also a reflection
    const auto points = plan(5, jtsk, 500.0, a);
    const auto e      = estimateHelmert(points, plane(TransformModel::AFFINE_2D));
    CHECK((e.transform.matrix - a.matrix).cwiseAbs().maxCoeff() < 1.0e-11);
    CHECK((e.transform.apply(points[0].source) - points[0].target).norm() < 1.0e-8);
    CHECK(e.dof == 4);
    CHECK_FALSE(e.mirrored);
}

TEST_CASE("Helmert 2D: accuracy and tests agree with a simulation", "[geodesy][helmert]")
{
    LinearTransform affine = similarity2d({1000.0, 5000.0}, 0.4, 0.0);
    affine.matrix << 0.8, 0.5, -0.4, 1.2;
    const auto rotated = similarity2d({1000.0, 5000.0}, 2.2, 1.0e-3);
    for (const auto& [model, t] : {std::pair{TransformModel::SIMILARITY_2D, rotated},
                                   std::pair{TransformModel::AFFINE_2D, affine}}) {
        const auto      exact = plan(6, {300.0, 200.0}, 100.0, t);
        HelmertSettings s     = plane(model);
        s.scaleBySigma0       = false;
        s.significance        = 0.05;
        HelmertSettings posterior = s;
        posterior.scaleBySigma0   = true;
        const Eigen::VectorXd truth = estimateHelmert(exact, s).parameters;

        constexpr int    RUNS = 2000;
        std::mt19937     rng(21);
        std::normal_distribution<double> normal;
        Eigen::VectorXd  sum = Eigen::VectorXd::Zero(truth.size());
        int              alarms = 0, posteriorAlarms = 0;
        HelmertEstimate  e;
        for (int r = 0; r < RUNS; ++r) {
            auto points = exact;
            for (IdenticalPoint& p : points) {
                for (int i = 0; i < 2; ++i) {
                    p.source(i) += SIGMA * normal(rng);
                    p.target(i) += 2.0 * SIGMA * normal(rng);
                }
            }
            e = estimateHelmert(points, s);
            sum += (e.parameters - truth).cwiseAbs2();
            for (const auto& p : e.points) alarms += p.suspicious ? 1 : 0;
            for (const auto& p : estimateHelmert(points, posterior).points) {
                posteriorAlarms += p.suspicious ? 1 : 0;
            }
        }
        for (Eigen::Index i = 0; i < truth.size(); ++i) {
            CHECK_THAT(sum(i) / RUNS, WithinRel(e.covariance(i, i), 0.12));
        }
        CHECK_THAT(alarms / (6.0 * RUNS), WithinAbs(0.05, 0.01));
        CHECK_THAT(posteriorAlarms / (6.0 * RUNS), WithinAbs(0.05, 0.01));
    }
}

TEST_CASE("Helmert: swapped axes are recognised", "[geodesy][helmert]")
{
    std::mt19937 rng(2);
    auto         swapped = plan(6, {0.0, 0.0}, 100.0, similarity2d({5.0, 6.0}, 0.3, 0.0));
    for (IdenticalPoint& p : swapped) p.target = Eigen::Vector2d(p.target(1), p.target(0));
    CHECK(estimateHelmert(swapped, plane(TransformModel::SIMILARITY_2D)).mirrored);

    auto solid = network(6, Eigen::Vector3d::Zero(), 100.0, NONE);
    for (IdenticalPoint& p : solid) p.target(2) = -p.target(2);
    addNoise(solid, rng);
    CHECK(estimateHelmert(solid, {}).mirrored);

    // A flat network fits with both signs of the third axis: no alarm.
    auto flat = network(6, Eigen::Vector3d::Zero(), 100.0, NONE);
    for (IdenticalPoint& p : flat) p.source(2) = p.target(2) = 0.0;
    addNoise(flat, rng);
    CHECK_FALSE(estimateHelmert(flat, {}).mirrored);
}

TEST_CASE("Helmert 2D: files with and without a height", "[geodesy][helmert]")
{
    const auto t = similarity2d({450000.0, 1200000.0}, 1.0, 0.0);
    auto       points = plan(4, {0.0, 0.0}, 100.0, t);
    CHECK_THROWS_AS(estimateHelmert(points, {}), DataException);       // 2 coordinates, 3D model
    points.resize(2);
    CHECK_THROWS_AS(estimateHelmert(points, plane(TransformModel::AFFINE_2D)), DataException);

    const auto path = std::filesystem::temp_directory_path()
                    / ("loki_test_helmert_" + std::to_string(std::random_device{}()) + ".csv");
    GeodesyInputConfig input;
    input.file           = path.string();
    input.pointNames     = true;
    input.stateSize      = 2;
    input.accuracyFormat = "sigma_correlation";
    const auto load = [&](const std::string& text) {
        { std::ofstream(path) << text; }
        return io::GeodesyLoader(AppConfig{}, input).load();
    };
    CHECK(load("A;1;2;300\nB;3;4;310\n").covariances.empty());
    const auto r = load("A;1;2;0.1;0.2;0.5\n");
    CHECK_THAT(r.covariances[0](0, 1), WithinAbs(0.01, 1.0e-15));
    CHECK_THROWS_AS(load("A;1;2;300;1;0;0;1;0;1\n"), ParseException);
    std::filesystem::remove(path);
}
