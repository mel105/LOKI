#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <loki/core/exceptions.hpp>
#include <loki/geodesy/levellingAdjustment.hpp>
#include <loki/geodesy/networkAnalyzer.hpp>
#include <loki/geodesy/networkConfigLoader.hpp>

#include <nlohmann/json.hpp>

#include <cmath>
#include <filesystem>
#include <fstream>
#include <optional>
#include <random>
#include <string>
#include <vector>

using namespace loki;
using namespace loki::geodesy;
using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinRel;

namespace {

constexpr double MM = 1.0e-3;

LevellingSettings aPriori()
{
    LevellingSettings s;
    s.scaleBySigma0 = false;
    return s;
}

/// Grid of 3 x 3 points with its diagonals; points 0 and 8 are known.
struct Grid {
    std::vector<LevellingPoint>       points;
    std::vector<LevellingObservation> observations;
    std::vector<double>               heights;
};

Grid makeGrid(std::mt19937& gen, bool noise)
{
    Grid                             g;
    std::normal_distribution<double> normal(0.0, 1.0);
    for (std::size_t i = 0; i < 9; ++i) {
        g.heights.push_back(200.0 + 13.7 * static_cast<double>((i * 5) % 9));
        g.points.push_back({"P" + std::to_string(i), std::nullopt, 0.0});
    }
    g.points[0].height = g.heights[0];
    g.points[8].height = g.heights[8] + (noise ? 2.0 * MM * normal(gen) : 0.0);
    g.points[8].sigma  = 2.0 * MM;
    const auto add = [&](std::size_t a, std::size_t b, double sigma) {
        g.observations.push_back({a, b, g.heights[b] - g.heights[a]
                                            + (noise ? sigma * normal(gen) : 0.0), sigma});
    };
    for (std::size_t r = 0; r < 3; ++r) {
        for (std::size_t c = 0; c < 3; ++c) {
            const std::size_t i = 3 * r + c;
            if (c < 2) add(i, i + 1, (1.0 + 0.2 * static_cast<double>(i)) * MM);
            if (r < 2) add(i + 3, i, (2.0 - 0.1 * static_cast<double>(i)) * MM);
            if (r < 2 && c < 2) add(i, i + 4, 1.5 * MM);
        }
    }
    return g;
}

} // namespace

TEST_CASE("levelling: a loop is closed in proportion to the lengths", "[levelling]")
{
    // Lengths 1, 2 and 5 km, closure +8 mm, one fixed point.
    const std::vector<LevellingPoint> points{{"A", 100.0, 0.0}, {"B", std::nullopt, 0.0},
                                             {"C", std::nullopt, 0.0}};
    const std::vector<LevellingObservation> observations{
        {0, 1, 1.000, MM}, {1, 2, 2.000, std::sqrt(2.0) * MM}, {2, 0, -2.992, std::sqrt(5.0) * MM}};
    const auto closures = levellingClosures(points, observations);
    REQUIRE(closures.size() == 1);
    CHECK(closures[0].isLoop);
    CHECK_THAT(std::abs(closures[0].closure), WithinAbs(8.0 * MM, 1e-12));
    CHECK_THAT(closures[0].sigma, WithinAbs(std::sqrt(8.0) * MM, 1e-15));

    const LevellingEstimate e = adjustLevelling(points, observations, aPriori());
    CHECK(e.dof == 1);
    CHECK_THAT(e.observations[0].correction, WithinAbs(-1.0 * MM, 1e-12));
    CHECK_THAT(e.observations[1].correction, WithinAbs(-2.0 * MM, 1e-12));
    CHECK_THAT(e.observations[2].correction, WithinAbs(-5.0 * MM, 1e-12));
    CHECK_THAT(e.heights(1), WithinAbs(100.999, 1e-11));
    CHECK_THAT(e.heights(2), WithinAbs(102.997, 1e-11));
    // vTPv = closure^2 / total variance = 64 / 8
    CHECK_THAT(e.sigma0, WithinRel(std::sqrt(8.0), 1e-10));
    // B by 1 km from one side and 7 km from the other one.
    CHECK_THAT(e.covariance(1, 1), WithinRel(7.0 / 8.0 * MM * MM, 1e-10));
    CHECK_THAT(e.observations[2].redundancy, WithinRel(5.0 / 8.0, 1e-10));
}

TEST_CASE("levelling: a point between two known heights is their weighted mean", "[levelling]")
{
    const std::vector<LevellingPoint> points{{"A", 100.0, 0.0}, {"B", 110.0, 3.0 * MM},
                                             {"P", std::nullopt, 0.0}};
    const std::vector<LevellingObservation> observations{{0, 2, 4.000, 2.0 * MM},
                                                         {2, 1, 6.010, 4.0 * MM}};
    // P = 104.000 +- 2 mm from A and 103.990 +- 5 mm from B.
    const LevellingEstimate e = adjustLevelling(points, observations, aPriori());
    const double            p = 1.0 / 4.0;
    const double            q = 1.0 / 25.0;
    CHECK_THAT(e.heights(2), WithinAbs((104.0 * p + 103.99 * q) / (p + q), 1e-11));
    CHECK_THAT(e.covariance(2, 2), WithinRel(MM * MM / (p + q), 1e-10));
    CHECK(e.covariance(0, 0) == 0.0);
    REQUIRE(e.benchmarks[1]);
    CHECK_FALSE(e.benchmarks[0]);
    CHECK_THAT(e.heights(1) - 110.0, WithinAbs(e.benchmarks[1]->correction, 1e-11));

    const auto closures = levellingClosures(points, observations);
    REQUIRE(closures.size() == 1);
    CHECK_FALSE(closures[0].isLoop);
    CHECK_THAT(std::abs(closures[0].closure), WithinAbs(10.0 * MM, 1e-11));
    CHECK_THAT(closures[0].sigma, WithinRel(std::sqrt(4.0 + 16.0 + 9.0) * MM, 1e-12));
}

TEST_CASE("levelling: unknown heights and conditions agree", "[levelling]")
{
    std::mt19937 gen(3);
    for (int trial = 0; trial < 20; ++trial) {
        Grid g = makeGrid(gen, true);
        if (trial % 2 == 1) g.points[4] = {"P4", g.heights[4] + 3.0 * MM, 0.0};
        const LevellingEstimate e = adjustLevelling(g.points, g.observations, {});
        CHECK(e.comparison.conditions == static_cast<std::size_t>(e.dof));
        CHECK(e.comparison.height < 1e-9);
        CHECK(e.comparison.correction < 1e-9);
        CHECK(e.comparison.sigma < 1e-9);
        double redundancy = e.benchmarks[8]->redundancy;
        for (const LevellingResidual& r : e.observations) redundancy += r.redundancy;
        CHECK_THAT(redundancy, WithinAbs(e.dof, 1e-9));
    }
}

TEST_CASE("levelling: exact measurements give the exact heights", "[levelling]")
{
    std::mt19937            gen(1);
    const Grid              g = makeGrid(gen, false);
    const LevellingEstimate e = adjustLevelling(g.points, g.observations, aPriori());
    for (std::size_t i = 0; i < g.heights.size(); ++i) {
        CHECK_THAT(e.heights(static_cast<Eigen::Index>(i)), WithinAbs(g.heights[i], 1e-10));
    }
    CHECK(e.sigma0 < 1e-6);
}

TEST_CASE("levelling: accuracy and tests agree with a simulation", "[levelling]")
{
    constexpr int     RUNS = 3000;
    std::mt19937      gen(11);
    LevellingSettings settings = aPriori();
    settings.significance      = 0.05;
    Eigen::VectorXd sum        = Eigen::VectorXd::Zero(9);
    double          sigma0     = 0.0;
    double          alarms     = 0.0;
    double          alarmsT    = 0.0;
    double          tests      = 0.0;
    LevellingEstimate e;
    for (int k = 0; k < RUNS; ++k) {
        const Grid g = makeGrid(gen, true);
        e            = adjustLevelling(g.points, g.observations, settings);
        for (std::size_t i = 0; i < 9; ++i) {
            sum(static_cast<Eigen::Index>(i)) +=
                std::pow(e.heights(static_cast<Eigen::Index>(i)) - g.heights[i], 2);
        }
        sigma0 += e.sigma0 * e.sigma0;
        settings.scaleBySigma0 = true;
        const LevellingEstimate t = adjustLevelling(g.points, g.observations, settings);
        settings.scaleBySigma0 = false;
        for (std::size_t i = 0; i < e.observations.size(); ++i) {
            alarms  += e.observations[i].suspicious ? 1.0 : 0.0;
            alarmsT += t.observations[i].suspicious ? 1.0 : 0.0;
            tests   += 1.0;
        }
    }
    for (Eigen::Index i = 1; i < 9; ++i) {
        CHECK_THAT(sum(i) / RUNS, WithinRel(e.covariance(i, i), 0.12));
    }
    CHECK_THAT(sigma0 / RUNS, WithinRel(1.0, 0.03));
    CHECK_THAT(alarms / tests, WithinAbs(0.05, 0.006));
    CHECK_THAT(alarmsT / tests, WithinAbs(0.05, 0.006));
}

TEST_CASE("levelling: a gross error is found, measured and left out", "[levelling]")
{
    std::mt19937      gen(5);
    Grid              g = makeGrid(gen, true);
    LevellingSettings settings;
    const LevellingEstimate good = adjustLevelling(g.points, g.observations, settings);
    g.observations[4].difference += 0.050;

    const LevellingEstimate bad = adjustLevelling(g.points, g.observations, settings);
    CHECK(bad.observations[4].suspicious);
    CHECK(bad.observations[4].used);
    CHECK_THAT(bad.observations[4].grossError, WithinAbs(0.050, 0.006));

    settings.removeOutliers      = true;
    const LevellingEstimate left = adjustLevelling(g.points, g.observations, settings);
    for (std::size_t i = 0; i < g.observations.size(); ++i) {
        CHECK(left.observations[i].used == (i != 4));
    }
    CHECK(left.dof == good.dof - 1);
    CHECK_THAT(left.observations[4].grossError, WithinAbs(0.050, 0.006));
    // The error estimated with the measurement in the network is the same as without it.
    CHECK_THAT(left.observations[4].grossError, WithinAbs(bad.observations[4].grossError, 1e-10));
    CHECK((left.heights - good.heights).cwiseAbs().maxCoeff() < 3.0 * MM);
    CHECK(left.comparison.height < 1e-9);
}

TEST_CASE("levelling: a wrong known height is left out", "[levelling]")
{
    std::mt19937 gen(6);
    Grid         g = makeGrid(gen, true);
    g.points[2]    = {"P2", g.heights[2], 1.0 * MM};
    g.points[8].height = *g.points[8].height + 0.100;
    LevellingSettings settings;
    settings.removeOutliers   = true;
    const LevellingEstimate e = adjustLevelling(g.points, g.observations, settings);
    REQUIRE(e.benchmarks[8]);
    CHECK_FALSE(e.benchmarks[8]->used);
    CHECK(e.benchmarks[2]->used);
    CHECK_THAT(e.benchmarks[8]->grossError, WithinAbs(0.100, 0.010));
    CHECK_THAT(e.heights(8), WithinAbs(g.heights[8], 5.0 * MM));
    CHECK(e.comparison.height < 1e-9);
}

TEST_CASE("levelling: two parts of one line cannot be told apart", "[levelling]")
{
    std::mt19937 gen(8);
    Grid         g = makeGrid(gen, true);
    // Point X divides a line from 1 to 7 into two measurements.
    g.points.push_back({"X", std::nullopt, 0.0});
    const std::size_t first = g.observations.size();
    g.observations.push_back({1, 9, 5.0 + 0.080, 1.0 * MM});
    g.observations.push_back({9, 7, g.heights[7] - g.heights[1] - 5.0, 2.0 * MM});
    for (const bool remove : {false, true}) {
        LevellingSettings settings;
        settings.removeOutliers   = remove;
        const LevellingEstimate e = adjustLevelling(g.points, g.observations, settings);
        for (const std::size_t i : {first, first + 1}) {
            CHECK(e.observations[i].suspicious);
            CHECK(e.observations[i].used);
            CHECK(e.observations[i].group == 1);
        }
    }
}

TEST_CASE("levelling: network without redundancy", "[levelling]")
{
    const std::vector<LevellingPoint> points{{"A", 50.0, 0.0}, {"B", std::nullopt, 0.0},
                                             {"C", std::nullopt, 0.0}};
    const LevellingEstimate e =
        adjustLevelling(points, {{0, 1, 1.0, MM}, {2, 1, 3.0, 2.0 * MM}}, {});
    CHECK(e.dof == 0);
    CHECK(std::isnan(e.sigma0));
    CHECK_THAT(e.heights(2), WithinAbs(48.0, 1e-12));
    CHECK_THAT(e.covariance(2, 2), WithinRel(5.0 * MM * MM, 1e-10));
    CHECK(std::isnan(e.observations[0].pValue));
    CHECK_FALSE(e.observations[0].suspicious);
    CHECK(e.comparison.conditions == 0);
    CHECK(e.comparison.height < 1e-12);
}

TEST_CASE("levelling: networks that cannot be computed", "[levelling]")
{
    const LevellingPoint a{"A", 10.0, 0.0};
    const LevellingPoint b{"B", std::nullopt, 0.0};
    const LevellingPoint c{"C", std::nullopt, 0.0};
    const LevellingPoint d{"D", std::nullopt, 0.0};
    CHECK_THROWS_AS(adjustLevelling({a, b, c, d}, {{0, 1, 1.0, MM}, {2, 3, 1.0, MM}}, {}),
                    DataException);
    CHECK_THROWS_AS(adjustLevelling({b, c}, {{0, 1, 1.0, MM}}, {}), DataException);
    CHECK_THROWS_AS(adjustLevelling({a, b}, {{0, 1, 1.0, 0.0}}, {}), DataException);
    CHECK_THROWS_AS(adjustLevelling({a, b}, {{1, 1, 1.0, MM}}, {}), DataException);
    CHECK_THROWS_AS(adjustLevelling({a, b}, {}, {}), DataException);
    CHECK_THROWS_AS(adjustLevelling({a, LevellingPoint{"E", 11.0, 0.0}}, {{0, 1, 1.0, MM}}, {}),
                    DataException);
}

// -----------------------------------------------------------------------------
//  Files and configuration
// -----------------------------------------------------------------------------

namespace {

/// Own directory of every test case, they can run at the same time.
class Workspace {
public:
    Workspace() : m_root(std::filesystem::temp_directory_path()
                         / ("loki_test_levelling_" + std::to_string(std::random_device{}())))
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
        cfg.network.points.file       = "points.csv";
        cfg.network.observations.file = "lines.csv";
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

TEST_CASE("network files: empty cells, comments and Windows line ends", "[levelling]")
{
    const Workspace w;
    w.write("points.csv", "# comment\r\nA; 100.5 ;;10;20\r\nB;101.5;2;;\r\nC;;;30;40\r\n\r\nD\r\n");
    w.write("lines.csv", "A;C;0.25;4\r\nC;B;0.75;1;\r\nC;E;1;1\r\n");
    NetworkAppConfig  cfg  = w.config();
    const NetworkData data = loadNetwork(cfg);
    REQUIRE(data.points.size() == 4);
    CHECK(data.points[0].id == "A");
    CHECK(data.points[0].height == 100.5);
    CHECK(data.points[0].plan->y() == 20.0);
    CHECK(data.points[1].sigmaMm == 2.0);
    CHECK_FALSE(data.points[1].plan);
    CHECK_FALSE(data.points[2].height);
    REQUIRE(data.observations.size() == 3);

    cfg.network.unitSigmaMm    = 1.5;
    const NetworkResult result = NetworkAnalyzer(cfg).run(data);
    CHECK_THAT(result.observations[0].sigma, WithinAbs(3.0 * MM, 1e-15));
    CHECK(result.unused == std::vector<std::string>{"D"});
    REQUIRE(result.points.size() == 4);
    CHECK(result.points[3].id == "E");
    CHECK_THAT(result.estimate.heights(3), WithinAbs(101.75, 1e-9));
    CHECK(std::filesystem::exists(cfg.csvDir / "network_lines_points.csv"));
    CHECK(std::filesystem::exists(cfg.csvDir / "network_lines_closures.csv"));

    cfg.network.weights = "sigma";
    CHECK_THAT(NetworkAnalyzer(cfg).estimate(data).observations[0].sigma, WithinAbs(4.0 * MM, 1e-15));
}

TEST_CASE("network files: mistakes are reported", "[levelling]")
{
    const Workspace        w;
    const NetworkAppConfig cfg = w.config();
    w.write("points.csv", "A;100\n");
    CHECK_THROWS_AS(loadNetwork(cfg), FileNotFoundException);
    for (const char* wrong : {"A;B;1\n", "A;B;1,5;2\n", "A;B;1;0\n", "A;;1;1\n", "A;B;1;1;1\n"}) {
        w.write("lines.csv", wrong);
        CHECK_THROWS_AS(loadNetwork(cfg), ParseException);
    }
    w.write("lines.csv", "# nothing\n");
    CHECK_THROWS_AS(loadNetwork(cfg), DataException);
    w.write("lines.csv", "A;B;1;1\n");
    for (const char* wrong : {"A;x\n", "A;;2\n", "A;1;-2\n", "A;1;0;5\n", ";1\n"}) {
        w.write("points.csv", wrong);
        CHECK_THROWS_AS(loadNetwork(cfg), ParseException);
    }
    w.write("points.csv", "A;1\nA;2\n");
    CHECK_THROWS_AS(NetworkAnalyzer(cfg).estimate(loadNetwork(cfg)), DataException);
}

TEST_CASE("network config: defaults and checks", "[levelling]")
{
    nlohmann::json j = {{"points", {{"file", "p.csv"}}}, {"observations", {{"file", "o.csv"}}}};
    const NetworkConfig c = NetworkConfigLoader::parse(j);
    CHECK(c.weights == "length");
    CHECK(c.unitSigmaMm == 1.0);
    CHECK(c.closureLimit == 2.5);
    const auto refuses = [&j](const char* key, const nlohmann::json& value) {
        nlohmann::json wrong = j;
        wrong[key]           = value;
        CHECK_THROWS_AS(NetworkConfigLoader::parse(wrong), ConfigException);
    };
    refuses("weights", "km");
    refuses("unit_sigma_mm", 0.0);
    refuses("closure_limit", -1.0);
    refuses("plane_axes", "ne");
    refuses("variance", "x");
    refuses("outliers", "x");
    refuses("significance", 1.0);
    refuses("points", nlohmann::json::object());
}
