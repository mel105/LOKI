#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <loki/core/exceptions.hpp>
#include <loki/geodesy/horizontalAdjustment.hpp>
#include <loki/geodesy/horizontalAnalyzer.hpp>
#include <loki/geodesy/networkConfigLoader.hpp>

#include <nlohmann/json.hpp>

#include <cmath>
#include <filesystem>
#include <fstream>
#include <numbers>
#include <optional>
#include <random>
#include <string>
#include <vector>

using namespace loki;
using namespace loki::geodesy;
using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinRel;

namespace {

constexpr double MM   = 1.0e-3;
constexpr double GON  = std::numbers::pi / 200.0;
constexpr double MGON = GON * 1.0e-3;

double bearing(const Eigen::Vector2d& a, const Eigen::Vector2d& b)
{
    return std::atan2(b.x() - a.x(), b.y() - a.y());
}

/// Measurements computed from true coordinates, with noise when a generator is given.
class Survey {
public:
    std::vector<Eigen::Vector2d> truth;
    std::vector<PlanPoint>       points;
    std::vector<PlanObservation> observations;

    explicit Survey(std::mt19937* gen = nullptr) : m_gen(gen) {}

    std::size_t point(double x, double y, PlanPointRole role, bool withPosition = true)
    {
        PlanPoint p;
        p.id   = "P" + std::to_string(points.size());
        p.role = role;
        truth.emplace_back(x, y);
        if (withPosition) p.position = truth.back();
        points.push_back(p);
        return points.size() - 1;
    }
    void distance(std::size_t a, std::size_t b, double sigma, double error = 0.0)
    {
        add(PlanObservationType::DISTANCE, a, b, 0, 0,
            (truth[b] - truth[a]).norm() + error, sigma);
    }
    void direction(std::size_t a, std::size_t b, std::size_t set, double orientation, double sigma)
    {
        add(PlanObservationType::DIRECTION, a, b, 0, set,
            bearing(truth[a], truth[b]) - orientation, sigma);
    }
    void angle(std::size_t s, std::size_t left, std::size_t right, double sigma)
    {
        add(PlanObservationType::ANGLE, s, left, right, 0,
            bearing(truth[s], truth[right]) - bearing(truth[s], truth[left]), sigma);
    }
    void bearingTo(std::size_t a, std::size_t b, double sigma)
    {
        add(PlanObservationType::BEARING, a, b, 0, 0, bearing(truth[a], truth[b]), sigma);
    }
    void vector(std::size_t a, std::size_t b, double sigma)
    {
        PlanObservation o{};
        o.type       = PlanObservationType::VECTOR;
        o.station    = a;
        o.target     = b;
        o.value      = truth[b] - truth[a] + Eigen::Vector2d(noise(sigma), noise(sigma));
        o.covariance = sigma * sigma * Eigen::Matrix2d::Identity();
        observations.push_back(o);
    }

    [[nodiscard]] double largestError(const HorizontalEstimate& e) const
    {
        double out = 0.0;
        for (std::size_t i = 0; i < truth.size(); ++i) {
            out = std::max(out, (e.positions[i] - truth[i]).cwiseAbs().maxCoeff());
        }
        return out;
    }

private:
    std::mt19937* m_gen;

    double noise(double sigma)
    {
        return m_gen ? std::normal_distribution<double>(0.0, sigma)(*m_gen) : 0.0;
    }
    void add(PlanObservationType type, std::size_t a, std::size_t b, std::size_t c, std::size_t set,
             double value, double sigma)
    {
        PlanObservation o{};
        o.type             = type;
        o.station          = a;
        o.target           = b;
        o.secondTarget     = c;
        o.set              = set;
        o.value.x()        = value + noise(sigma);
        o.covariance(0, 0) = sigma * sigma;
        observations.push_back(o);
    }
};

/// Five points, all sights as directions, most of them as distances.
Survey braced(std::mt19937* gen, bool known = true)
{
    Survey s(gen);
    s.point(480000.0, 5390000.0, PlanPointRole::FIXED);
    s.point(480900.0, 5390100.0, known ? PlanPointRole::FIXED : PlanPointRole::NEW);
    s.point(480850.0, 5390870.0, PlanPointRole::NEW);
    s.point(480080.0, 5390790.0, PlanPointRole::NEW);
    s.point(480460.0, 5390430.0, PlanPointRole::NEW);
    for (std::size_t a = 0; a < 5; ++a) {
        for (std::size_t b = 0; b < 5; ++b) {
            if (a == b) continue;
            s.direction(a, b, a, 0.7 * static_cast<double>(a), 1.0 * MGON);
            if (a < b) s.distance(a, b, 3.0 * MM);
        }
    }
    return s;
}

} // namespace

TEST_CASE("horizontal: polar point and its accuracy", "[horizontal]")
{
    Survey s;
    s.point(1000.0, 1000.0, PlanPointRole::FIXED);
    s.point(1000.0, 1500.0, PlanPointRole::NEW, false);     // 500 m to the north
    s.bearingTo(0, 1, 2.0 * MGON);
    s.distance(0, 1, 4.0 * MM);
    const HorizontalEstimate e = adjustHorizontal(s.points, s.observations, {});
    CHECK(e.dof == 0);
    CHECK(std::isnan(e.sigma0));
    CHECK(s.largestError(e) < 1e-9);
    CHECK_THAT(std::sqrt(e.covariance(2, 2)), WithinRel(500.0 * 2.0 * MGON, 1e-9));
    CHECK_THAT(std::sqrt(e.covariance(3, 3)), WithinRel(4.0 * MM, 1e-9));
    CHECK(std::isnan(e.observations[0].pValue));
    CHECK(std::isnan(e.observations[0].detectable));
}

TEST_CASE("horizontal: approximate coordinates come from the measurements", "[horizontal]")
{
    SECTION("traverse with directions and distances")
    {
        Survey s;
        s.point(0.0, 0.0, PlanPointRole::FIXED);
        s.point(100.0, 300.0, PlanPointRole::FIXED);
        for (int i = 0; i < 4; ++i) s.point(200.0 * (i + 1), 40.0 * i * i, PlanPointRole::NEW, false);
        const std::vector<std::size_t> route{1, 0, 2, 3, 4, 5};
        for (std::size_t i = 1; i + 1 < route.size(); ++i) {
            s.direction(route[i], route[i - 1], i, 1.0 + static_cast<double>(i), MGON);
            s.direction(route[i], route[i + 1], i, 1.0 + static_cast<double>(i), MGON);
            s.distance(route[i], route[i + 1], MM);
        }
        CHECK(s.largestError(adjustHorizontal(s.points, s.observations, {})) < 1e-8);
    }
    SECTION("free station, then an intersection of angles")
    {
        Survey s;
        s.point(0.0, 0.0, PlanPointRole::FIXED);
        s.point(400.0, 30.0, PlanPointRole::FIXED);
        s.point(210.0, -300.0, PlanPointRole::NEW, false);
        s.point(150.0, 500.0, PlanPointRole::NEW, false);
        s.direction(2, 0, 0, 2.5, MGON);
        s.direction(2, 1, 0, 2.5, MGON);
        s.distance(2, 0, MM);
        s.distance(2, 1, MM);
        s.angle(0, 3, 1, MGON);
        s.angle(1, 0, 3, MGON);
        CHECK(s.largestError(adjustHorizontal(s.points, s.observations, {})) < 1e-8);
    }
    SECTION("vectors against their direction")
    {
        Survey s;
        s.point(0.0, 0.0, PlanPointRole::NEW, false);
        s.point(400.0, 30.0, PlanPointRole::NEW, false);
        s.point(210.0, -300.0, PlanPointRole::FIXED);
        s.vector(0, 1, MM);
        s.vector(1, 2, MM);
        CHECK(s.largestError(adjustHorizontal(s.points, s.observations, {})) < 1e-9);
    }
    SECTION("a point that cannot be computed is named")
    {
        Survey s;
        s.point(0.0, 0.0, PlanPointRole::FIXED);
        s.point(400.0, 30.0, PlanPointRole::FIXED);
        s.point(210.0, -300.0, PlanPointRole::NEW, false);
        s.distance(0, 2, MM);
        s.distance(1, 2, MM);
        CHECK_THROWS_AS(adjustHorizontal(s.points, s.observations, {}), DataException);
        s.points[2].position = Eigen::Vector2d(200.0, -280.0);      // two solutions, this one is near
        CHECK(s.largestError(adjustHorizontal(s.points, s.observations, {})) < 1e-8);
    }
}

TEST_CASE("horizontal: accuracy and tests agree with a simulation", "[horizontal]")
{
    constexpr int       RUNS = 1500;
    std::mt19937        gen(21);
    HorizontalSettings  settings;
    settings.scaleBySigma0 = false;
    settings.significance  = 0.05;
    Eigen::MatrixXd    sum = Eigen::MatrixXd::Zero(10, 10);
    double             sigma0 = 0.0, alarms = 0.0, tests = 0.0;
    HorizontalEstimate e;
    for (int k = 0; k < RUNS; ++k) {
        const Survey s = braced(&gen);
        e              = adjustHorizontal(s.points, s.observations, settings);
        Eigen::VectorXd error(10);
        for (std::size_t i = 0; i < 5; ++i) {
            error.segment<2>(static_cast<Eigen::Index>(2 * i)) = e.positions[i] - s.truth[i];
        }
        sum    += error * error.transpose() / RUNS;
        sigma0 += e.sigma0 * e.sigma0 / RUNS;
        for (const PlanResidual& r : e.observations) {
            alarms += r.suspicious ? 1.0 : 0.0;
            tests  += 1.0;
        }
    }
    for (Eigen::Index i = 4; i < 10; ++i) {
        CHECK_THAT(sum(i, i), WithinRel(e.covariance(i, i), 0.16));
        for (Eigen::Index k = 4; k < i; ++k) {
            const double scale = std::sqrt(e.covariance(i, i) * e.covariance(k, k));
            CHECK_THAT(sum(i, k) / scale, WithinAbs(e.covariance(i, k) / scale, 0.13));
        }
    }
    CHECK_THAT(sigma0, WithinRel(1.0, 0.03));
    CHECK_THAT(alarms / tests, WithinAbs(0.05, 0.006));
}

TEST_CASE("horizontal: the smallest detectable error is found as often as asked", "[horizontal]")
{
    constexpr int      RUNS = 1200;
    std::mt19937       gen(4);
    HorizontalSettings settings;
    settings.scaleBySigma0 = false;
    settings.significance  = 0.01;
    settings.power         = 0.7;
    const Survey exact     = braced(nullptr);
    const std::size_t place = 1;                    // a distance
    REQUIRE(exact.observations[place].type == PlanObservationType::DISTANCE);
    const HorizontalEstimate plan = adjustHorizontal(exact.points, exact.observations, settings);
    const double detectable = plan.observations[place].detectable;
    double       found      = 0.0;
    for (int k = 0; k < RUNS; ++k) {
        Survey s = braced(&gen);
        s.observations[place].value.x() += detectable;
        found += adjustHorizontal(s.points, s.observations, settings).observations[place].suspicious
                     ? 1.0 / RUNS : 0.0;
    }
    CHECK_THAT(found, WithinAbs(0.7, 0.045));

    // The error moves the point by the given influence.
    Survey moved = exact;
    moved.observations[place].value.x() += detectable;
    const HorizontalEstimate e = adjustHorizontal(moved.points, moved.observations, settings);
    const std::size_t        p = plan.observations[place].influencePoint;
    CHECK_THAT((e.positions[p] - exact.truth[p]).norm(),
               WithinRel(plan.observations[place].influence, 1e-3));
}

TEST_CASE("horizontal: free network", "[horizontal]")
{
    std::mt19937       gen(9);
    Survey             s = braced(&gen);
    HorizontalSettings settings;
    settings.free              = true;
    const HorizontalEstimate a = adjustHorizontal(s.points, s.observations, settings);
    CHECK(a.defect == 3);
    // Shifts and rotation to the approximate coordinates are zero in the sum.
    Eigen::Vector2d sum = Eigen::Vector2d::Zero();
    for (std::size_t i = 0; i < 5; ++i) sum += a.positions[i] - a.approximate[i];
    CHECK(sum.norm() < 1e-7);
    // The mean position of the network is exact, it is the datum.
    Eigen::MatrixXd mean = Eigen::MatrixXd::Zero(1, 10);
    for (Eigen::Index i = 0; i < 10; i += 2) mean(0, i) = 0.2;
    CHECK(std::abs((mean * a.covariance * mean.transpose())(0, 0)) < 1e-14);

    // Shape, corrections and tests do not depend on the datum.
    std::vector<PlanPoint> moved = s.points;
    for (PlanPoint& p : moved) *p.position += Eigen::Vector2d(0.3 + 1e-4 * p.position->y() / 5e6, -0.2);
    const HorizontalEstimate b = adjustHorizontal(moved, s.observations, settings);
    CHECK_THAT(b.sigma0, WithinRel(a.sigma0, 1e-6));
    for (std::size_t i = 0; i < s.observations.size(); ++i) {
        CHECK_THAT(b.observations[i].pValue, WithinAbs(a.observations[i].pValue, 1e-5));
    }
    CHECK_THAT((b.positions[2] - b.positions[4]).norm(),
               WithinAbs((a.positions[2] - a.positions[4]).norm(), 1e-8));

    // Directions only: the scale is free too; a vector gives rotation and scale.
    Survey d;
    d.truth = s.truth;
    d.points = s.points;
    for (const PlanObservation& o : s.observations) {
        if (o.type == PlanObservationType::DIRECTION) d.observations.push_back(o);
    }
    CHECK(adjustHorizontal(d.points, d.observations, settings).defect == 4);
    d.vector(0, 2, 2.0 * MM);
    CHECK(adjustHorizontal(d.points, d.observations, settings).defect == 2);
}

TEST_CASE("horizontal: scale of the distances", "[horizontal]")
{
    Survey s = braced(nullptr);
    for (PlanObservation& o : s.observations) {
        if (o.type == PlanObservationType::DISTANCE) o.value.x() *= 1.0 + 40.0e-6;
    }
    HorizontalSettings settings;
    settings.estimateScale     = true;
    const HorizontalEstimate e = adjustHorizontal(s.points, s.observations, settings);
    CHECK_THAT(e.scale, WithinAbs(40.0e-6, 1e-10));
    CHECK(e.sigmaScale > 0.0);
    CHECK(s.largestError(e) < 1e-7);
}

TEST_CASE("horizontal: a gross error is left out, a pair without a check is not", "[horizontal]")
{
    std::mt19937       gen(2);
    Survey             s = braced(&gen);
    HorizontalSettings settings;
    settings.removeOutliers = true;
    s.observations[1].value.x() += 0.060;
    const HorizontalEstimate e = adjustHorizontal(s.points, s.observations, settings);
    for (std::size_t i = 0; i < s.observations.size(); ++i) CHECK(e.observations[i].used == (i != 1));
    CHECK_THAT(e.observations[1].grossError.x(), WithinAbs(0.060, 0.012));
    CHECK(s.largestError(e) < 0.010);

    // Point 5 has two distances and one direction: they are checked only together.
    s.observations[1].value.x() -= 0.060;
    s.point(480500.0, 5390950.0, PlanPointRole::NEW);
    const std::size_t first = s.observations.size();
    s.distance(2, 5, 3.0 * MM);
    s.distance(3, 5, 3.0 * MM, 0.120);
    s.distance(4, 5, 3.0 * MM);
    const HorizontalEstimate g = adjustHorizontal(s.points, s.observations, settings);
    for (std::size_t i = first; i < first + 3; ++i) {
        CHECK(g.observations[i].used);
        CHECK(g.observations[i].suspicious);
        CHECK(g.observations[i].group == 1);
    }
}

TEST_CASE("horizontal: networks that cannot be computed", "[horizontal]")
{
    Survey s = braced(nullptr);
    for (PlanPoint& p : s.points) p.role = PlanPointRole::NEW;
    CHECK_THROWS_AS(adjustHorizontal(s.points, s.observations, {}), DataException);
    s.points[0].role = PlanPointRole::FIXED;            // the rotation is still free
    CHECK_THROWS_AS(adjustHorizontal(s.points, s.observations, {}), DataException);
    s.points[1].role = PlanPointRole::FIXED;
    CHECK_NOTHROW(adjustHorizontal(s.points, s.observations, {}));

    s.point(481000.0, 5391000.0, PlanPointRole::NEW);   // one distance is not enough
    s.distance(0, 5, MM);
    CHECK_THROWS_AS(adjustHorizontal(s.points, s.observations, {}), DataException);
    s.observations.back().covariance.setZero();
    CHECK_THROWS_AS(adjustHorizontal(s.points, s.observations, {}), DataException);
    CHECK_THROWS_AS(adjustHorizontal(s.points, {}, {}), DataException);
}

// -----------------------------------------------------------------------------
//  Files and configuration
// -----------------------------------------------------------------------------

namespace {

/// Own directory of every test case, they can run at the same time.
class Workspace {
public:
    Workspace() : m_root(std::filesystem::temp_directory_path()
                         / ("loki_test_horizontal_" + std::to_string(std::random_device{}())))
    {
        std::filesystem::remove_all(m_root);
        std::filesystem::create_directories(m_root / "INPUT");
    }
    ~Workspace()
    {
        std::error_code ignored;
        std::filesystem::remove_all(m_root, ignored);
    }
    Workspace(const Workspace&)            = delete;
    Workspace& operator=(const Workspace&) = delete;

    [[nodiscard]] NetworkAppConfig config() const
    {
        NetworkAppConfig cfg;
        cfg.workspace                 = m_root;
        cfg.csvDir                    = m_root / "OUTPUT" / "CSV";
        cfg.protocolsDir              = m_root / "OUTPUT" / "PROTOCOLS";
        cfg.network.type              = "horizontal";
        cfg.network.points.file       = "points.csv";
        cfg.network.observations.file = "sights.csv";
        return cfg;
    }
    void write(const std::string& name, const std::string& text) const
    {
        std::ofstream(m_root / "INPUT" / name) << text;
    }

private:
    std::filesystem::path m_root;
};

} // namespace

TEST_CASE("horizontal files: all types of measurements", "[horizontal]")
{
    const Workspace w;
    w.write("points.csv", "# comment\nA;fixed;0;0\nB;weighted;0;100;2;3;0.5\nZ;new\nC\n");
    w.write("sights.csv", "distance;A;C;100\r\ndistance;B;C;141.4214;5\ndirection;A;B;10;2;1\n"
                          "direction;A;C;110;;1\ndirection;A;C;50;;2\nangle;C;A;B;50\n"
                          "bearing;A;C;100;3\nvector;B;C;100;-100;4;5;-0.2\n");
    NetworkAppConfig     cfg  = w.config();
    const HorizontalData data = loadHorizontalNetwork(cfg);
    REQUIRE(data.points.size() == 3);
    CHECK(data.unused == std::vector<std::string>{"Z"});
    CHECK_THAT(data.points[1].covariance(0, 1), WithinAbs(3.0 * MM * MM, 1e-15));
    REQUIRE(data.observations.size() == 8);
    CHECK_THAT(std::sqrt(data.observations[0].covariance(0, 0)),
               WithinAbs(std::hypot(2.0, 0.2) * MM, 1e-12));
    CHECK_THAT(data.observations[2].value.x(), WithinAbs(10.0 * GON, 1e-14));
    CHECK_THAT(std::sqrt(data.observations[2].covariance(0, 0)), WithinAbs(2.0 * MGON, 1e-14));
    CHECK(data.observations[3].set == data.observations[2].set);
    CHECK(data.observations[4].set != data.observations[2].set);
    CHECK(data.sets == std::vector<std::string>{"A, 1", "A, 2"});
    CHECK(data.points[data.observations[5].secondTarget].id == "B");

    const HorizontalEstimate e = HorizontalAnalyzer(cfg).run(data);
    CHECK_THAT(e.positions[2].x(), WithinAbs(100.0, 1e-3));
    CHECK_THAT(e.positions[2].y(), WithinAbs(0.0, 1e-3));
    CHECK(std::filesystem::exists(cfg.csvDir / "network_sights_positions.csv"));
    CHECK(std::filesystem::exists(cfg.csvDir / "network_sights_measurements.csv"));
    CHECK(std::filesystem::exists(cfg.protocolsDir / "network_sights_protocol.txt"));

    cfg.network.horizontal.angleUnit = "deg";
    const HorizontalData degrees = loadHorizontalNetwork(cfg);
    CHECK_THAT(degrees.observations[2].value.x(), WithinAbs(std::numbers::pi / 18.0, 1e-14));
    CHECK_THAT(std::sqrt(degrees.observations[2].covariance(0, 0)),
               WithinAbs(2.0 * std::numbers::pi / 648000.0, 1e-14));
}

TEST_CASE("horizontal plan: accuracy of a network that is not measured yet", "[horizontal]")
{
    const Workspace w;
    w.write("points.csv", "A;fixed;0;0\nB;weighted;0;100;2;3;0.5\nC;new;100;0\nD;new;100;100\n");
    const auto run = [&](const std::string& sights, const std::string& task) {
        w.write("sights.csv", sights);
        NetworkAppConfig cfg     = w.config();
        cfg.network.task         = task;
        cfg.network.variance     = task == "plan" ? "a_posteriori" : "a_priori";    // ignored in a plan
        const HorizontalAnalyzer analyzer(cfg);
        HorizontalData data = loadHorizontalNetwork(cfg);
        if (task == "plan") data = analyzer.planned(std::move(data));
        return std::pair{data, analyzer.estimate(data)};
    };
    // The same network measured without errors and planned with empty or any other values.
    const auto [measured, real] = run(
        "distance;A;C;100\ndistance;B;C;141.42135623731;5\ndirection;B;A;30;2\ndirection;B;C;380\n"
        "direction;B;D;330\nangle;C;A;D;100\nbearing;A;C;100;3\nvector;B;C;100;-100;4;5;-0.2\n"
        "distance;C;D;100\n", "adjust");
    const auto [plan, expected] = run(
        "distance;A;C\ndistance;B;C;;5\ndirection;B;A;;2\ndirection;B;C\ndirection;B;D;77\n"
        "angle;C;A;D;\nbearing;A;C;;3\nvector;B;C;;;4;5;-0.2\ndistance;C;D;5\n", "plan");
    CHECK((expected.covariance - real.covariance).norm() < 1e-9 * real.covariance.norm());
    CHECK(expected.positions[3] == Eigen::Vector2d(100.0, 100.0));
    REQUIRE(plan.observations.size() == measured.observations.size());
    constexpr std::size_t ANGLE = 5;
    for (std::size_t i = 0; i < plan.observations.size(); ++i) {
        CHECK_THAT(expected.observations[i].redundancy, WithinAbs(real.observations[i].redundancy, 1e-8));
        if (i == ANGLE) {       // only the angle sees D from the side
            CHECK(std::isnan(expected.observations[i].detectable));
            CHECK(std::isnan(real.observations[i].detectable));
        } else {
            CHECK_THAT(expected.observations[i].detectable, WithinRel(real.observations[i].detectable, 1e-6));
        }
        // The first reading of a set is zero.
        const double zero = plan.observations[i].type == PlanObservationType::DIRECTION ? 30.0 * GON : 0.0;
        const double turn = plan.observations[i].value.x() + zero - measured.observations[i].value.x();
        CHECK_THAT(std::remainder(turn, 2.0 * std::numbers::pi), WithinAbs(0.0, 1e-9));
    }

    // Nothing checks a polar point.
    const auto polar = run("bearing;A;C\ndistance;A;C\n", "plan").second;
    CHECK(polar.dof == 0);
    CHECK(std::isnan(polar.observations[0].detectable));
    CHECK(polar.covariance.allFinite());

    NetworkAppConfig cfg = w.config();
    cfg.network.task     = "plan";
    w.write("sights.csv", "bearing;A;E\ndistance;A;E\n");
    CHECK_THROWS_AS(loadHorizontalNetwork(cfg), DataException);
    w.write("sights.csv", "bearing;A;C\ndistance;A;C\ndistance;A;D\n");
    const HorizontalData weak = loadHorizontalNetwork(cfg);
    CHECK_THROWS_AS(HorizontalAnalyzer(cfg).run(weak), DataException);
    w.write("sights.csv", "bearing;A;C\ndistance;A;C\n");
    (void)HorizontalAnalyzer(cfg).run(loadHorizontalNetwork(cfg));
    CHECK(std::filesystem::exists(cfg.csvDir / "network_sights_plan_positions.csv"));
    CHECK(std::filesystem::exists(cfg.csvDir / "network_sights_plan_measurements.csv"));
    CHECK(std::filesystem::exists(cfg.protocolsDir / "network_sights_plan_protocol.txt"));
}

TEST_CASE("horizontal files and config: mistakes are reported", "[horizontal]")
{
    const Workspace        w;
    const NetworkAppConfig cfg = w.config();
    w.write("points.csv", "A;fixed;0;0\n");
    for (const char* wrong : {"length;A;B;1\n", "distance;A;B\n", "distance;A;B;1;0\n",
                              "distance;A;B;1;1;1\n", "angle;A;B;1\n", "vector;A;B;1;1\n",
                              "vector;A;B;1;1;1;1;1.0\n", "direction;A;;1\n"}) {
        w.write("sights.csv", wrong);
        CHECK_THROWS_AS(loadHorizontalNetwork(cfg), ParseException);
    }
    w.write("sights.csv", "distance;A;B;1\n");
    for (const char* wrong : {"A;known;0;0\n", "A;fixed;0\n", "A;weighted;0;0\n",
                              "A;fixed;0;0;1;1\n", "A;new;5\n"}) {
        w.write("points.csv", wrong);
        CHECK_THROWS_AS(loadHorizontalNetwork(cfg), ParseException);
    }
    const auto refuses = [](const char* key, const nlohmann::json& value) {
        nlohmann::json j = {{"points", {{"file", "p.csv"}}}, {"observations", {{"file", "o.csv"}}}};
        CHECK_NOTHROW(NetworkConfigLoader::parse(j));
        j["horizontal"][key] = value;
        CHECK_THROWS_AS(NetworkConfigLoader::parse(j), ConfigException);
    };
    nlohmann::json plan = {{"points", {{"file", "p.csv"}}}, {"observations", {{"file", "o.csv"}}},
                           {"type", "horizontal"}, {"task", "plan"}};
    CHECK(NetworkConfigLoader::parse(plan).isPlan());
    plan["type"] = "levelling";
    CHECK_THROWS_AS(NetworkConfigLoader::parse(plan), ConfigException);
    refuses("angle_unit", "rad");
    refuses("datum", "x");
    refuses("direction_sigma", 0.0);
    refuses("distance_sigma_mm", -1.0);
    refuses("confidence_level", 1.0);
    refuses("power", 0.0);
}
