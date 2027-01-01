#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <loki/core/exceptions.hpp>
#include <loki/geodesy/coordTransform.hpp>
#include <loki/geodesy/networkConfigLoader.hpp>
#include <loki/geodesy/spatialAdjustment.hpp>
#include <loki/geodesy/spatialAnalyzer.hpp>
#include <loki/math/ellipsoid.hpp>

#include <nlohmann/json.hpp>

#include <cmath>
#include <filesystem>
#include <fstream>
#include <numbers>
#include <random>
#include <sstream>
#include <string>
#include <vector>

using namespace loki;
using namespace loki::geodesy;
using Catch::Matchers::ContainsSubstring;
using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinRel;
using Role = NetworkPointRole;
using Type = SpatialObservationType;

namespace {

constexpr double MM     = 1.0e-3;
constexpr double DEG    = std::numbers::pi / 180.0;
constexpr double MGON   = std::numbers::pi / 200.0e3;
constexpr double ARCSEC = DEG / 3600.0;
constexpr double RADIUS = 6371000.0;
constexpr double NO_POSITION = -1.0;

const loki::math::Ellipsoid ELL = loki::math::makeEllipsoid("GRS80");

Eigen::Vector3d ecef(double lat, double lon, double h)
{
    const EcefPoint p = geod2ecef({lat, lon, h}, ELL);
    return {p.x, p.y, p.z};
}

/// Measurements computed from true coordinates, with noise when a generator is given.
class Survey {
public:
    std::vector<Eigen::Vector3d>    truth;
    std::vector<SpatialPoint>       points;
    std::vector<SpatialObservation> observations;
    double                          refraction{0.13};

    explicit Survey(std::mt19937* gen = nullptr) : m_gen(gen) {}

    /// Point about x, y metres from 49 N, 20 E; sigma is the accuracy of a weighted one.
    std::size_t point(double x, double y, double h, Role role, double sigma = 0.0)
    {
        SpatialPoint p;
        p.id   = "P" + std::to_string(points.size());
        p.role = role;
        truth.push_back(ecef(49.0 + y / 111200.0, 20.0 + x / 73200.0, h));
        if (sigma != NO_POSITION) p.position = truth.back();
        if (role == Role::WEIGHTED) {
            p.covariance = sigma * sigma * Eigen::Matrix3d::Identity();
            p.position   = truth.back() + Eigen::Vector3d(noise(sigma), noise(sigma), noise(sigma));
        }
        points.push_back(p);
        return points.size() - 1;
    }
    /// Horizontal angle of the sight from the north.
    [[nodiscard]] double azimuth(std::size_t a, std::size_t b) const
    {
        const Eigen::Vector3d d = axes(a) * (truth[b] - truth[a]);
        return std::atan2(d.x(), d.y());
    }
    void distance(std::size_t a, std::size_t b, double sigma, double hi = 0.0, double ht = 0.0)
    {
        sight(Type::DISTANCE, a, b, line(a, b, hi, ht).norm(), sigma, hi, ht);
    }
    void zenith(std::size_t a, std::size_t b, double sigma, double hi = 0.0, double ht = 0.0)
    {
        const Eigen::Vector3d d = line(a, b, hi, ht);
        const double          z = std::acos((axes(a) * d).z() / d.norm());
        sight(Type::ZENITH, a, b, z - refraction * d.norm() / (2.0 * RADIUS), sigma, hi, ht);
    }
    void direction(std::size_t a, std::size_t b, double sigma)
    {
        add(Type::DIRECTION, a, b, azimuth(a, b) - 0.3 * static_cast<double>(a + 1), sigma).set = a;
    }
    void angle(std::size_t s, std::size_t left, std::size_t right, double sigma)
    {
        add(Type::ANGLE, s, left, azimuth(s, right) - azimuth(s, left), sigma).secondTarget = right;
    }
    void azimuthTo(std::size_t a, std::size_t b, double sigma)
    {
        add(Type::AZIMUTH, a, b, azimuth(a, b), sigma);
    }
    void height(std::size_t a, std::size_t b, double sigma)
    {
        const auto level = [&](std::size_t p) { return geodetic(p).h - points[p].geoidHeight.value_or(0.0); };
        add(Type::HEIGHT, a, b, level(b) - level(a), sigma);
    }
    void vector(std::size_t a, std::size_t b, double sigma)
    {
        SpatialObservation& o = add(Type::VECTOR, a, b, 0.0, sigma);
        o.value      = truth[b] - truth[a] + Eigen::Vector3d(noise(sigma), noise(sigma), noise(sigma));
        o.covariance = sigma * sigma * Eigen::Matrix3d::Identity();
    }
    /// Direction, distance and zenith angle.
    void polar(std::size_t a, std::size_t b, double hi = 1.6, double ht = 1.4)
    {
        direction(a, b, MGON);
        distance(a, b, 2.0 * MM, hi, ht);
        zenith(a, b, 1.5 * MGON, hi, ht);
    }
    [[nodiscard]] double largestError(const SpatialEstimate& e) const
    {
        double out = 0.0;
        for (std::size_t i = 0; i < truth.size(); ++i) {
            out = std::max(out, (e.positions[i] - truth[i]).norm());
        }
        return out;
    }

private:
    std::mt19937* m_gen;

    double noise(double sigma)
    {
        return m_gen ? std::normal_distribution<double>(0.0, sigma)(*m_gen) : 0.0;
    }
    [[nodiscard]] GeodPoint geodetic(std::size_t p) const
    {
        return ecef2geod({truth[p].x(), truth[p].y(), truth[p].z()}, ELL);
    }
    /// East, north and up of the plumb line.
    [[nodiscard]] Eigen::Matrix3d axes(std::size_t p) const
    {
        const GeodPoint g = geodetic(p);
        return ecefEnuRotMat(g.lat + points[p].deflection.x() / DEG,
                             g.lon + points[p].deflection.y() / DEG / std::cos(g.lat * DEG));
    }
    [[nodiscard]] Eigen::Vector3d line(std::size_t a, std::size_t b, double hi, double ht) const
    {
        return truth[b] + ht * axes(b).row(2).transpose() - truth[a] - hi * axes(a).row(2).transpose();
    }
    SpatialObservation& add(Type type, std::size_t a, std::size_t b, double value, double sigma)
    {
        SpatialObservation o{};
        o.type             = type;
        o.station          = a;
        o.target           = b;
        o.value.x()        = value + noise(sigma);
        o.covariance(0, 0) = sigma * sigma;
        observations.push_back(o);
        return observations.back();
    }
    void sight(Type type, std::size_t a, std::size_t b, double value, double sigma, double hi, double ht)
    {
        SpatialObservation& o = add(type, a, b, value, sigma);
        o.instrumentHeight    = hi;
        o.targetHeight        = ht;
    }
};

/// Network with two fixed, one weighted and two new points, every type of measurement.
Survey network(std::mt19937* gen = nullptr, bool freePoints = false)
{
    Survey            s(gen);
    const double      none = freePoints ? 0.0 : NO_POSITION;
    const std::size_t a = s.point(0, 0, 500, freePoints ? Role::NEW : Role::FIXED);
    const std::size_t b = s.point(900, 100, 620, freePoints ? Role::NEW : Role::FIXED);
    const std::size_t c = s.point(200, 800, 560, freePoints ? Role::NEW : Role::WEIGHTED, 4.0 * MM);
    const std::size_t d = s.point(500, 400, 710, Role::NEW, none);
    const std::size_t f = s.point(800, 900, 540, Role::NEW, none);
    for (const auto& [i, k] : {std::pair{a, b}, {a, c}, {a, d}, {b, a}, {b, d}, {b, f}, {c, a}, {c, d},
                               {c, f}, {d, a}, {d, b}, {d, c}, {d, f}, {f, b}, {f, c}, {f, d}}) {
        s.polar(i, k);
    }
    s.height(c, f, 1.0 * MM);
    return s;
}

std::filesystem::path writeFiles(const std::string& name, const std::string& points,
                                 const std::string& measurements)
{
    const auto dir = std::filesystem::temp_directory_path()
                     / ("loki_test_spatial_" + name + std::to_string(std::random_device{}()));
    std::filesystem::create_directories(dir / "INPUT");
    std::ofstream(dir / "INPUT/points.csv") << points;
    std::ofstream(dir / "INPUT/sights.csv") << measurements;
    return dir;
}

NetworkAppConfig configOf(const std::filesystem::path& dir, const nlohmann::json& spatial,
                          const std::string& axes = "en")
{
    NetworkAppConfig cfg;
    cfg.workspace    = dir;
    cfg.csvDir       = dir / "OUTPUT/CSV";
    cfg.protocolsDir = dir / "OUTPUT/PROTOCOLS";
    cfg.network      = NetworkConfigLoader::parse({{"type", "spatial"}, {"points", {{"file", "points.csv"}}},
                                              {"observations", {{"file", "sights.csv"}}},
                                              {"plane_axes", axes}, {"spatial", spatial}});
    std::filesystem::create_directories(cfg.csvDir);
    return cfg;
}

std::string contentOf(const std::filesystem::path& path)
{
    std::ostringstream out;
    out << std::ifstream(path).rdbuf();
    return out.str();
}

} // namespace

TEST_CASE("A zenith angle contains the curvature of the Earth and refraction", "[geodesy][spatial]")
{
    // Two points of the same height, 2 km apart: the other one is under the horizon.
    Survey            s;
    const std::size_t a = s.point(0, 0, 300, Role::FIXED);
    const std::size_t b = s.point(0, 2000, 300, Role::NEW, NO_POSITION);
    const double      length = (s.truth[b] - s.truth[a]).norm();
    const double      radius = ELL.M(49.0 * DEG) + 300.0;
    s.azimuthTo(a, b, MGON);
    s.distance(a, b, MM);
    SpatialObservation z{};
    z.type             = Type::ZENITH;
    z.station          = a;
    z.target           = b;
    z.value.x()        = 0.5 * std::numbers::pi + length / (2.0 * radius) - 0.2 * length / (2.0 * RADIUS);
    z.covariance(0, 0) = MGON * MGON;
    s.observations.push_back(z);
    SpatialSettings settings;
    settings.refraction = 0.2;
    const SpatialEstimate e = adjustSpatial(s.points, s.observations, settings);
    REQUIRE((e.positions[b] - s.truth[b]).norm() < 0.01 * MM);

    // Without them the height would be wrong by (1 - k) s^2 / 2R = 25 cm.
    settings.refraction = 1.0;
    const SpatialEstimate flat = adjustSpatial(s.points, s.observations, settings);
    const Eigen::Vector3d up   = s.truth[b].normalized();
    REQUIRE_THAT(up.dot(s.truth[b] - flat.positions[b]), WithinAbs(0.8 * length * length / (2.0 * RADIUS), 2.0 * MM));
}

TEST_CASE("Exact measurements in space give the true coordinates", "[geodesy][spatial]")
{
    SECTION("sights and levelling, new points without coordinates") {
        const Survey          s = network();
        const SpatialEstimate e = adjustSpatial(s.points, s.observations, {});
        REQUIRE(s.largestError(e) < 0.001 * MM);
        REQUIRE(e.unknowns == 3 * 3 + 5);
        REQUIRE(e.dof == 16 * 3 + 1 + 3 - 14);
        REQUIRE(e.defect == 0);
        REQUIRE(e.covariance.topLeftCorner<6, 6>().norm() == 0.0);
    }
    SECTION("deflections of the vertical, geoid, angles, azimuth, vector") {
        Survey            s;
        const std::size_t a = s.point(0, 0, 500, Role::FIXED);
        const std::size_t b = s.point(700, 300, 640, Role::NEW, NO_POSITION);
        const std::size_t c = s.point(-200, 900, 450, Role::NEW, NO_POSITION);
        const std::size_t d = s.point(4000, 3000, 900, Role::NEW, NO_POSITION);
        s.points[a].deflection  = {6.0 * ARCSEC, -4.0 * ARCSEC};
        s.points[b].deflection  = {-3.0 * ARCSEC, 8.0 * ARCSEC};
        s.points[a].geoidHeight = 41.20;
        s.points[c].geoidHeight = 41.26;
        s.azimuthTo(a, b, MGON);
        s.angle(a, b, c, MGON);
        s.distance(a, b, MM, 1.5, 1.7);
        s.zenith(a, b, MGON, 1.5, 1.7);
        s.distance(b, c, MM);
        s.distance(a, c, MM);
        s.height(a, c, MM);
        s.vector(b, d, 5.0 * MM);
        REQUIRE(s.largestError(adjustSpatial(s.points, s.observations, {})) < 0.001 * MM);

        // The deflection moves the height by 700 m * 8 arcsec, it must not be ignored.
        for (SpatialPoint& p : s.points) p.deflection.setZero();
        REQUIRE(s.largestError(adjustSpatial(s.points, s.observations, {})) > 10.0 * MM);
    }
    SECTION("free station") {
        Survey            s;
        const std::size_t a = s.point(0, 0, 500, Role::FIXED);
        const std::size_t b = s.point(700, 300, 640, Role::FIXED);
        const std::size_t f = s.point(300, -500, 530, Role::NEW, NO_POSITION);
        s.polar(f, a);
        s.polar(f, b);
        REQUIRE(s.largestError(adjustSpatial(s.points, s.observations, {})) < 0.001 * MM);
    }
}

TEST_CASE("Scale and refraction are estimated from the measurements", "[geodesy][spatial]")
{
    Survey s = network();
    for (SpatialObservation& o : s.observations) {
        if (o.type == Type::DISTANCE) o.value.x() *= 1.0 + 20.0e-6;
    }
    SpatialSettings settings;
    settings.estimateScale      = true;
    settings.estimateRefraction = true;
    settings.refraction         = 0.5;             // only a start, the truth is 0.13
    const SpatialEstimate e = adjustSpatial(s.points, s.observations, settings);
    REQUIRE_THAT(e.scale, WithinAbs(20.0e-6, 1.0e-9));
    REQUIRE_THAT(e.refraction, WithinAbs(0.13, 1.0e-4));
    REQUIRE(e.sigmaRefraction > 0.0);
    REQUIRE(s.largestError(e) < 0.01 * MM);
}

TEST_CASE("The accuracy of a network in space agrees with a simulation", "[geodesy][spatial]")
{
    // Errors divided by their covariance have a chi-square distribution with a mean of 3.
    std::mt19937    gen(7);
    SpatialSettings settings;
    settings.scaleBySigma0 = false;
    constexpr int   RUNS = 60;
    double          statistic = 0.0, global = 0.0;
    for (int i = 0; i < RUNS; ++i) {
        const Survey          s = network(&gen);
        const SpatialEstimate e = adjustSpatial(s.points, s.observations, settings);
        for (const std::size_t p : {std::size_t{3}, std::size_t{4}}) {
            const Eigen::Vector3d d = e.positions[p] - s.truth[p];
            const Eigen::Matrix3d c = e.covariance.block<3, 3>(static_cast<Eigen::Index>(3 * p),
                                                               static_cast<Eigen::Index>(3 * p));
            statistic += d.dot(c.ldlt().solve(d)) / (2.0 * RUNS);
        }
        global += e.sigma0 * e.sigma0 / RUNS;
    }
    REQUIRE_THAT(statistic, WithinAbs(3.0, 0.8));
    REQUIRE_THAT(global, WithinAbs(1.0, 0.1));
}

TEST_CASE("A free network in space keeps its shape and stays near the given coordinates", "[geodesy][spatial]")
{
    std::mt19937    gen(3);
    const Survey    s = network(&gen, true);
    SpatialSettings settings;
    settings.free = true;
    const SpatialEstimate e = adjustSpatial(s.points, s.observations, settings);
    REQUIRE(e.defect == 4);            // zenith angles know the vertical
    REQUIRE(e.dof == 49 - 20 + 4);
    Eigen::Vector3d sum = Eigen::Vector3d::Zero();
    for (std::size_t p = 0; p < s.truth.size(); ++p) sum += e.positions[p] - s.truth[p];
    REQUIRE(sum.norm() < 1.0e-6);

    // The corrections do not depend on the place of the network, here 3 m away and turned.
    Survey                moved = s;
    const Eigen::Vector3d up    = s.truth[0].normalized();
    for (SpatialPoint& p : moved.points) {
        const Eigen::Vector3d d = *p.position - s.truth[0];
        *p.position += Eigen::Vector3d(1.0, 2.0, -2.0) + 1.0e-3 * up.cross(d);
    }
    const SpatialEstimate f = adjustSpatial(moved.points, moved.observations, settings);
    for (std::size_t i = 0; i < s.observations.size(); ++i) {
        const double unit = std::sqrt(s.observations[i].covariance(0, 0));
        REQUIRE_THAT(f.observations[i].correction.x() / unit,
                     WithinAbs(e.observations[i].correction.x() / unit, 1.0e-2));
    }

    // Vectors give the direction too.
    Survey vectors = s;
    vectors.vector(0, 4, 3.0 * MM);
    vectors.vector(1, 2, 3.0 * MM);
    REQUIRE(adjustSpatial(vectors.points, vectors.observations, settings).defect == 3);
}

TEST_CASE("A gross error in a network in space is found and left out", "[geodesy][spatial]")
{
    std::mt19937      gen(11);
    Survey            s    = network(&gen);
    constexpr std::size_t BAD = 8;             // zenith angle P0 - P3
    REQUIRE(s.observations[BAD].type == Type::ZENITH);
    s.observations[BAD].value.x() += 15.0 * MGON;
    SpatialSettings settings;
    const SpatialEstimate marked = adjustSpatial(s.points, s.observations, settings);
    REQUIRE(marked.observations[BAD].suspicious);
    settings.removeOutliers = true;
    const SpatialEstimate e = adjustSpatial(s.points, s.observations, settings);
    REQUIRE_FALSE(e.observations[BAD].used);
    REQUIRE_THAT(e.observations[BAD].grossError.x() / MGON, WithinAbs(15.0, 5.0));
    REQUIRE(s.largestError(e) < 12.0 * MM);
}

TEST_CASE("Networks in space that cannot be computed are refused", "[geodesy][spatial]")
{
    Survey            s;
    const std::size_t a = s.point(0, 0, 500, Role::FIXED);
    const std::size_t b = s.point(700, 300, 640, Role::NEW, NO_POSITION);
    s.azimuthTo(a, b, MGON);
    s.distance(a, b, MM);
    REQUIRE_THROWS_WITH(adjustSpatial(s.points, s.observations, {}), ContainsSubstring("height"));
    s.points[b].position = s.truth[b];
    REQUIRE_THROWS_AS(adjustSpatial(s.points, s.observations, {}), DataException);

    Survey          n = network(nullptr, true);
    SpatialSettings settings;
    settings.free          = true;
    settings.estimateScale = true;
    std::erase_if(n.observations, [](const auto& o) { return o.type == Type::HEIGHT; });
    REQUIRE_THROWS_WITH(adjustSpatial(n.points, n.observations, settings), ContainsSubstring("scale"));
    settings.estimateScale = false;
    std::erase_if(n.observations, [](const auto& o) { return o.type == Type::DISTANCE; });
    REQUIRE_THROWS_WITH(adjustSpatial(n.points, n.observations, settings), ContainsSubstring("size"));

    Survey face = network();
    face.observations[2].value.x() += std::numbers::pi;
    REQUIRE_THROWS_WITH(adjustSpatial(face.points, face.observations, {}), ContainsSubstring("zenith angle"));
}

TEST_CASE("Local coordinates keep distances at their mean height", "[geodesy][spatial]")
{
    for (const std::string axes : {"en", "yx"}) {
        NetworkConfig cfg;
        cfg.planeAxes = axes;
        const std::vector<Eigen::Vector3d> given{{1000, 2000, 700}, {6000, 2000, 700}, {3500, 4000, 700}};
        const SpatialFrame                 frame(cfg, given);
        REQUIRE_THAT((frame.toEcef(given[1]) - frame.toEcef(given[0])).norm(), WithinAbs(5000.0, 0.3 * MM));
        REQUIRE((frame.fromEcef(frame.toEcef({1500, 2500, 800})) - Eigen::Vector3d(1500, 2500, 800)).norm()
                < 0.001 * MM);
        // A vector between near points has the differences of the coordinates.
        const Eigen::Vector3d v = frame.vectorAxes() * (frame.toEcef({3510, 2670, 703}) - frame.toEcef({3500, 2665, 700}));
        REQUIRE((v - Eigen::Vector3d(10, 5, 3)).norm() < 0.1 * MM);
    }
}

TEST_CASE("The program computes a local network from files", "[geodesy][spatial]")
{
    // Tower of 30 m seen from two stations; U of the target = 130 m.
    const auto dir = writeFiles("local",
        "# point;role;E;N;H;sE;sN;sU\nA;fixed;100;200;100\nB;weighted;160;200;100;1;1;1\nZ;fixed;0;0;0\n",
        "distance;A;T;50.0000;1;0;0\nzenith;A;T;59.0334471;1.0\nazimuth;A;T;53.9893088\n"
        "distance;B;T;50.0000\nvector;A;B;60.000;0.000;0.000;2;2;2;0.1;0;0\nheight;A;T;30.0000;1\n");
    NetworkAppConfig cfg = configOf(dir, {{"refraction", 0.0}, {"confidence_level", 0.9}});
    const SpatialData data = loadSpatialNetwork(cfg);
    REQUIRE(data.points.size() == 3);
    REQUIRE(data.unused == std::vector<std::string>{"Z"});
    REQUIRE_THAT(std::sqrt(data.observations[3].covariance(0, 0)), WithinRel(std::hypot(2.0, 0.1) * MM, 1e-9));
    REQUIRE_THAT(data.observations[4].covariance(0, 1), WithinAbs(0.4e-6, 1e-15));

    const SpatialEstimate e = SpatialAnalyzer(cfg).run(data);
    REQUIRE(e.positions.size() == 3);
    const Eigen::Vector3d top = data.frame.fromEcef(e.positions[2]);
    REQUIRE((top - Eigen::Vector3d(130.0, 200.0 + std::sqrt(700.0), 130.0)).norm() < 0.5 * MM);
    const std::string protocol = contentOf(cfg.protocolsDir / "network_sights_protocol.txt");
    REQUIRE_THAT(protocol, ContainsSubstring("ERROR ELLIPSOIDS"));
    REQUIRE_THAT(protocol, ContainsSubstring("vector E"));
    REQUIRE_THAT(contentOf(cfg.csvDir / "network_sights_positions.csv"), ContainsSubstring("ellipsoid_3_m"));
    REQUIRE(std::filesystem::exists(cfg.csvDir / "network_sights_measurements.csv"));
    REQUIRE(std::filesystem::exists(cfg.csvDir / "network_sights_covariance.csv"));
    std::filesystem::remove_all(dir);
}

TEST_CASE("A plan in space gives the values and the accuracy of the real measurements", "[geodesy][spatial]")
{
    Survey s;
    s.refraction = 0.2;
    const std::size_t a = s.point(0, 0, 300, Role::FIXED), b = s.point(900, 50, 350, Role::WEIGHTED, 3 * MM);
    const std::size_t c = s.point(500, 800, 420, Role::NEW), d = s.point(200, 600, 510, Role::NEW);
    s.points[c].deflection  = {5.0 * ARCSEC, -3.0 * ARCSEC};
    s.points[d].geoidHeight = 0.4;
    for (const auto& [from, to] : {std::pair{a, b}, std::pair{a, c}, std::pair{a, d}, std::pair{b, c},
                                   std::pair{b, d}, std::pair{c, d}, std::pair{c, a}}) {
        s.direction(from, to, MGON);
        s.zenith(from, to, MGON, 1.6, 1.4);
        s.distance(from, to, 2 * MM, 1.6, 1.4);
    }
    s.angle(d, a, b, MGON);
    s.azimuthTo(a, d, 3 * MGON);
    s.height(a, d, MM);
    s.vector(b, d, 4 * MM);

    SpatialSettings settings;
    settings.refraction         = 0.2;
    settings.estimateRefraction = true;
    settings.scaleBySigma0      = false;
    std::vector<SpatialObservation> empty = s.observations;
    for (SpatialObservation& o : empty) {
        o.value = o.type == Type::DISTANCE || o.type == Type::ZENITH ? Eigen::Vector3d(1.0, 0.0, 0.0)
                                                                     : Eigen::Vector3d::Zero();
    }
    const std::vector<SpatialObservation> plan = expectedSpatial(s.points, empty, settings);
    std::vector<double> zero(s.points.size(), NAN);
    for (std::size_t i = 0; i < plan.size(); ++i) {
        const Eigen::Vector3d diff = plan[i].value - s.observations[i].value;
        if (plan[i].type == Type::DIRECTION) {
            if (std::isnan(zero[plan[i].set])) {
                REQUIRE_THAT(plan[i].value.x(), WithinAbs(0.0, 1e-11));
                zero[plan[i].set] = diff.x();
            }
            REQUIRE_THAT(std::remainder(diff.x() - zero[plan[i].set], 360.0 * DEG), WithinAbs(0.0, 1e-9));
        } else if (plan[i].type == Type::ANGLE || plan[i].type == Type::AZIMUTH) {
            REQUIRE_THAT(std::remainder(diff.x(), 360.0 * DEG), WithinAbs(0.0, 1e-9));
        } else {
            REQUIRE(diff.norm() < 1e-7);
        }
    }
    const SpatialEstimate expected = adjustSpatial(s.points, plan, settings);
    const SpatialEstimate real     = adjustSpatial(s.points, s.observations, settings);
    REQUIRE((expected.covariance - real.covariance).norm() < 1e-6 * real.covariance.norm());
    REQUIRE_THAT(expected.sigmaRefraction, WithinRel(real.sigmaRefraction, 1e-6));
    REQUIRE((expected.positions[d] - s.truth[d]).norm() < 1e-6);
}

TEST_CASE("National coordinates are connected to GNSS vectors and levelling", "[geodesy][spatial]")
{
    // S-JTSK and Bpv: a vector and a levelled difference between the same points must agree.
    NetworkConfig cfg;
    cfg.planeAxes           = "yx";
    cfg.spatial.coordinates = "jtsk";
    cfg.spatial.heights     = "bpv_sk";
    const SpatialFrame    frame(cfg, {});
    const Eigen::Vector3d p(340100.0, 1192300.0, 900.0), q(338200.0, 1190900.0, 1450.0);
    const Eigen::Vector3d v = frame.toEcef(q) - frame.toEcef(p);
    REQUIRE((frame.fromEcef(frame.toEcef(p)) - p).norm() < 0.01 * MM);

    std::ostringstream sights;
    sights.precision(13);
    sights << "vector;A;B;" << v.x() << ";" << v.y() << ";" << v.z() << ";3;3;3\nheight;A;B;550.0;1\n";
    const auto dir = writeFiles("jtsk", "A;fixed;340100;1192300;900\n", sights.str());
    const NetworkAppConfig cfgFiles = configOf(dir, {{"coordinates", "jtsk"}, {"heights", "bpv_sk"}}, "yx");
    const SpatialData      data     = loadSpatialNetwork(cfgFiles);
    const SpatialEstimate  e        = SpatialAnalyzer(cfgFiles).estimate(data);
    REQUIRE((data.frame.fromEcef(e.positions[1]) - q).norm() < 0.05 * MM);
    REQUIRE(e.sigma0 < 0.05);
    std::filesystem::remove_all(dir);
}

TEST_CASE("Wrong files and settings of a network in space are refused", "[geodesy][spatial]")
{
    const auto parse = [](const nlohmann::json& spatial) {
        return NetworkConfigLoader::parse({{"points", {{"file", "p"}}}, {"observations", {{"file", "o"}}},
                                           {"spatial", spatial}});
    };
    REQUIRE_THROWS_AS(parse({{"coordinates", "enu"}}), ConfigException);
    REQUIRE_THROWS_AS(parse({{"coordinates", "local"}, {"heights", "bpv_sk"}}), ConfigException);
    REQUIRE_THROWS_AS(parse({{"utm_zone", 0}}), ConfigException);
    REQUIRE_THROWS_AS(parse({{"zenith_sigma", 0.0}}), ConfigException);
    REQUIRE_THROWS_AS(parse({{"refraction", 13.0}}), ConfigException);

    const auto load = [](const std::string& points, const std::string& sights) {
        const auto dir = writeFiles("wrong", points, sights);
        try {
            (void)loadSpatialNetwork(configOf(dir, nlohmann::json::object()));
        } catch (...) {
            std::filesystem::remove_all(dir);
            throw;
        }
        std::filesystem::remove_all(dir);
    };
    const std::string points = "A;fixed;0;0;0\nB;new;9;9;9\n";
    REQUIRE_NOTHROW(load(points, "distance;A;B;10;1;1.5;1.6\n"));
    REQUIRE_THROWS_AS(load(points, "slope;A;B;10\n"), ParseException);
    REQUIRE_THROWS_AS(load(points, "distance;A;B;10;1;1.5;1.6;0\n"), ParseException);
    REQUIRE_THROWS_AS(load(points, "vector;A;B;1;2;3;1;1\n"), ParseException);
    REQUIRE_THROWS_AS(load(points, "vector;A;B;1;2;3;1;1;1;2\n"), ParseException);
    REQUIRE_THROWS_AS(load("A;fixed;0;0\n", "distance;A;B;10\n"), ParseException);
    REQUIRE_THROWS_AS(load("A;weighted;0;0;0\n", "distance;A;B;10\n"), ParseException);
    REQUIRE_THROWS_AS(load("A;fixed;0;0;0;1;1;1\n", "distance;A;B;10\n"), ParseException);
    REQUIRE_THROWS_AS(load("A;fixed;0;0;0\nA;new\n", "distance;A;B;10\n"), DataException);
    REQUIRE_THROWS_AS(load("A;new\n", "distance;A;B;10\n"), DataException);
}
