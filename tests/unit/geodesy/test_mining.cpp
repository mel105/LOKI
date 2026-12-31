#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <loki/core/exceptions.hpp>
#include <loki/geodesy/deformationConfigLoader.hpp>
#include <loki/geodesy/miningAnalyzer.hpp>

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
using Catch::Matchers::WithinRel;

namespace {

constexpr double PI = std::numbers::pi;

MinedPanel panel(std::vector<Eigen::Vector2d> vertices, double start = 0.0, double end = 0.0)
{
    return {"P", std::move(vertices), 2.5, 600.0, 0.8, start, end};
}

GroundState total(const std::vector<MinedStrip>& strips, const Eigen::Vector2d& at, const KnotheParameters& rock)
{
    GroundState sum;
    for (const MinedStrip& s : strips) sum.add(finalState(s, at, rock), 1.0);
    return sum;
}

/// Directory with a random name, tests can run at the same time.
struct Workspace {
    std::filesystem::path root = std::filesystem::temp_directory_path()
                               / ("loki_mining_" + std::to_string(std::random_device{}()));
    DeformationAppConfig  cfg;

    explicit Workspace(const nlohmann::json& mining)
    {
        std::filesystem::create_directories(root / "INPUT");
        cfg.workspace    = root;
        cfg.csvDir       = root / "OUTPUT" / "CSV";
        cfg.protocolsDir = root / "OUTPUT" / "PROTOCOLS";
        std::filesystem::create_directories(cfg.csvDir);
        cfg.deformation = DeformationConfigLoader::parse({{"task", "mining"}, {"mining", mining}});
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
};

} // namespace

TEST_CASE("Edge of a large mined area has the known extreme values", "[geodesy][mining]")
{
    // Half plane x > 0: subsidence a g (1 + erf(sqrt(pi) x / R)) / 2.
    const KnotheParameters rock;
    const double           r = 300.0, largest = 2.0, big = 1.0e5;
    const auto strips = minedStrips(panel({{0.0, -big}, {big, -big}, {big, big}, {0.0, big}}), rock);
    REQUIRE(strips.size() == 1);
    for (const double x : {-300.0, -100.0, 0.0, 50.0, 250.0}) {
        const GroundState s = finalState(strips[0], {x, 0.0}, rock);
        const double      q = x / r, bell = std::exp(-PI * q * q);
        CHECK_THAT(s.subsidence, WithinAbs(0.5 * largest * (1.0 + std::erf(std::sqrt(PI) * q)), 1.0e-9));
        CHECK_THAT(s.tilt.x(), WithinAbs(largest / r * bell, 1.0e-12));
        CHECK_THAT(s.tilt.y(), WithinAbs(0.0, 1.0e-12));
        CHECK_THAT(s.curvature(0, 0), WithinAbs(-2.0 * PI * q * largest / (r * r) * bell, 1.0e-14));
        CHECK_THAT(s.movement.x(), WithinAbs(0.4 * largest * bell, 1.0e-9));
        CHECK_THAT(s.strain(0, 0), WithinAbs(-0.8 * PI * q * largest / r * bell, 1.0e-12));
    }
    // Knothe: a point at the distance R sinks by 0.6 % of the largest value.
    CHECK_THAT(finalState(strips[0], {-r, 0.0}, rock).subsidence / largest, WithinAbs(0.0061, 1.0e-4));
}

TEST_CASE("Derivatives of the subsidence agree with differences", "[geodesy][mining]")
{
    // A concave panel; points inside, outside, on a side and in a vertex.
    const KnotheParameters rock{1.7, 0.32, 0.0};
    const std::vector<Eigen::Vector2d> shape{{0.0, 0.0}, {300.0, 40.0}, {320.0, 900.0}, {150.0, 400.0}, {-60.0, 800.0}};
    const auto   strips = minedStrips(panel(shape), rock);
    const double h      = 0.1;
    const auto   at     = [&](const Eigen::Vector2d& p) { return finalState(strips[0], p, rock); };
    for (const Eigen::Vector2d& p : {Eigen::Vector2d(100.0, 300.0), Eigen::Vector2d(-250.0, 500.0),
                                     Eigen::Vector2d(150.0, 20.0), Eigen::Vector2d(150.0, 400.0)}) {
        const GroundState s = at(p);
        for (int k = 0; k < 2; ++k) {
            const Eigen::Vector2d step = h * Eigen::Vector2d::Unit(k);
            const GroundState     a = at(p - step), b = at(p + step);
            CHECK_THAT(s.tilt(k), WithinAbs((b.subsidence - a.subsidence) / (2.0 * h), 1.0e-9));
            CHECK_THAT((s.curvature.col(k) - (b.tilt - a.tilt) / (2.0 * h)).norm(), WithinAbs(0.0, 1.0e-10));
            CHECK_THAT((s.strain.col(k) - (b.movement - a.movement) / (2.0 * h)).norm(), WithinAbs(0.0, 1.0e-8));
        }
        // The other direction of the vertices is the same panel.
        const std::vector<Eigen::Vector2d> back(shape.rbegin(), shape.rend());
        CHECK_THAT(finalState(minedStrips(panel(back), rock)[0], p, rock).subsidence, WithinAbs(s.subsidence, 1.0e-12));
    }
}

TEST_CASE("Strips give the panel together and follow the face", "[geodesy][mining]")
{
    const KnotheParameters rock{2.0, 0.4, 1.5};
    for (const bool reversed : {false, true}) {
        // The first side is at the south in both directions of the vertices.
        std::vector<Eigen::Vector2d> shape{{0.0, 0.0}, {300.0, 0.0}, {320.0, 900.0}, {150.0, 400.0}, {-60.0, 800.0}};
        if (reversed) shape = {{300.0, 0.0}, {0.0, 0.0}, {-60.0, 800.0}, {150.0, 400.0}, {320.0, 900.0}};
        const auto whole  = minedStrips(panel(shape), rock);
        const auto strips = minedStrips(panel(shape, 2025.0, 2027.0), rock);
        REQUIRE(strips.size() == 30);
        for (const Eigen::Vector2d& p : {Eigen::Vector2d(100.0, 300.0), Eigen::Vector2d(150.0, 700.0)}) {
            const GroundState a = total(whole, p, rock), b = total(strips, p, rock);
            CHECK_THAT(b.subsidence, WithinAbs(a.subsidence, 1.0e-10));
            CHECK_THAT((b.curvature - a.curvature).norm(), WithinAbs(0.0, 1.0e-14));
        }
        const auto lowest = [](const MinedStrip& s) {
            return std::min_element(s.vertices.begin(), s.vertices.end(),
                [](const Eigen::Vector2d& a, const Eigen::Vector2d& b) { return a.y() < b.y(); })->y();
        };
        CHECK(strips.front().time < strips.back().time);
        CHECK(lowest(strips.front()) < lowest(strips.back()));
    }
    const MinedStrip s{{}, 1.0, 1.0, 2025.0};
    CHECK(timeShare(s, 2024.9, rock) == 0.0);
    CHECK_THAT(timeShare(s, 2027.0, rock), WithinRel(1.0 - std::exp(-3.0), 1.0e-12));
    CHECK(timeShare(s, 2025.0, {2.0, 0.4, 0.0}) == 1.0);

    CHECK_THROWS_AS(minedStrips(panel({{0.0, 0.0}, {1.0, 0.0}}), rock), DataException);
    CHECK_THROWS_AS(minedStrips(panel({{0.0, 0.0}, {1.0, 0.0}, {0.0, 1.0}}, 2.0, 1.0), rock), DataException);
}

TEST_CASE("Dates are read and written", "[geodesy][mining]")
{
    CHECK(decimalYear("2027-01-01", "x") == 2027.0);
    CHECK_THAT(decimalYear("2028-12-31", "x"), WithinAbs(2028.0 + 365.0 / 366.0, 1.0e-12));
    CHECK(decimalYear("2027.5", "x") == 2027.5);
    for (const char* date : {"2024-02-29", "2027-12-31", "2028-01-01", "2028-07-04"}) {
        CHECK(dateText(decimalYear(date, "x")) == date);
    }
    for (const char* wrong : {"", "2027-02-29", "2027-13-01", "2027-06-30x", "1.6.2027", "12"}) {
        CHECK_THROWS_AS(decimalYear(wrong, "x"), ParseException);
    }
}

TEST_CASE("Mining from the files to the tables", "[geodesy][mining]")
{
    Workspace w({{"file", "m.csv"}, {"points_file", "p.csv"}, {"time_rate", 2.0}, {"map_points", 9},
                 {"dates", {"2026-06-30", "2025.5"}}});
    w.write("m.csv", "A;0;0;2;400;2025-01-01;2025-12-31\nA;200;0\nA;200;600\nA;0;600\n"
                     "B;220;0;2;400;2026-01-01;2026-12-31;0.2\nB;420;0\nB;420;600\nB;220;600\n");
    w.write("p.csv", "over A;100;300\nedge;0;300\n");
    const MiningData   data = loadMining(w.cfg);
    const MiningResult r    = MiningAnalyzer(w.cfg).run(data);
    REQUIRE(data.panels.size() == 2);
    CHECK(data.panels[0].factor == 0.8);
    CHECK(data.panels[1].factor == 0.2);
    REQUIRE(data.dates.size() == 2);
    CHECK(data.dates[0] < data.dates[1]);
    REQUIRE(r.maps.size() == 3);
    for (std::size_t i = 0; i < r.map.size(); ++i) {
        CHECK(r.maps[0][i].subsidence <= r.maps[1][i].subsidence);
        CHECK(r.maps[1][i].subsidence <= r.maps[2][i].subsidence);
    }
    CHECK(r.points[0].subsidence > r.points[1].subsidence);
    CHECK(r.points[1].movement.x() > 0.0);
    REQUIRE(r.history.size() == 2);
    CHECK(r.history[0].front().subsidence == 0.0);
    CHECK_THAT(r.history[0].back().subsidence, WithinRel(r.points[0].subsidence, 0.011));
    for (const char* name : {"ground", "panels", "places", "history"}) {
        CHECK(std::filesystem::exists(w.cfg.csvDir / ("deformation_m_" + std::string(name) + ".csv")));
    }
    CHECK(std::filesystem::exists(w.cfg.protocolsDir / "deformation_m_protocol.txt"));

    // Without times there is only the final state.
    Workspace n({{"file", "m.csv"}, {"map_points", 5}});
    n.write("m.csv", "A;0;0;2;400\nA;200;0\nA;200;600\nA;0;600\n");
    const MiningResult q = MiningAnalyzer(n.cfg).run(loadMining(n.cfg));
    CHECK(q.maps.size() == 1);
    CHECK(q.times.empty());
    CHECK_FALSE(std::filesystem::exists(n.cfg.csvDir / "deformation_m_history.csv"));

    const auto fails = [&](Workspace& at, const std::string& text) {
        at.write("m.csv", text);
        CHECK_THROWS_AS(MiningAnalyzer(at.cfg).estimate(loadMining(at.cfg)), LOKIException);
    };
    fails(n, "A;0;0;2\nA;200;0\nA;200;600\n");                          // no depth
    fails(n, "A;0;0;-2;400\nA;200;0\nA;200;600\n");
    fails(n, "A;0;0;2;400;;2025-01-01\nA;200;0\nA;200;600\n");          // an end without a start
    fails(n, "A;0;0;2;400;2026-01-01;2025-01-01\nA;200;0\nA;200;600\n");
    fails(n, "A;0;0;2;400;2025-01-01\nA;200;0\nA;200;600\nB;0;0;2;400\nB;200;0\nB;200;600\n");
    fails(w, "A;0;0;2;400\nA;200;0\nA;200;600\n");                      // dates without times

    const auto parse = [](const nlohmann::json& mining) {
        return DeformationConfigLoader::parse({{"task", "mining"}, {"mining", mining}});
    };
    CHECK_THROWS_AS(parse(nlohmann::json::object()), ConfigException);
    CHECK_THROWS_AS(parse({{"file", "a"}, {"tan_beta", 0}}), ConfigException);
    CHECK_THROWS_AS(parse({{"file", "a"}, {"subsidence_factor", 1.5}}), ConfigException);
    CHECK_THROWS_AS(parse({{"file", "a"}, {"time_rate", -1}}), ConfigException);
}

TEST_CASE("Principal values of a tensor", "[geodesy][mining]")
{
    Eigen::Matrix2d m;
    m << 3.0, 1.0, 1.0, 1.0;
    const PrincipalValues p = principalValues(m);
    CHECK_THAT(p.largest, WithinAbs(2.0 + std::sqrt(2.0), 1.0e-12));
    CHECK_THAT(p.smallest, WithinAbs(2.0 - std::sqrt(2.0), 1.0e-12));
    CHECK_THAT((m * p.direction - p.largest * p.direction).norm(), WithinAbs(0.0, 1.0e-12));
}
