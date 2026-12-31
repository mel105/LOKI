#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <loki/core/exceptions.hpp>
#include <loki/geodesy/crustLoadAnalyzer.hpp>
#include <loki/geodesy/deformationConfigLoader.hpp>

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
using Catch::Matchers::WithinRel;

namespace {

using Points = std::vector<Eigen::Vector2d>;

constexpr double PI = std::numbers::pi;

const LoadGreen& green()
{
    static const LoadGreen G(loadLoveTable(preliminaryEarth()));
    return G;
}

Points circle(const Eigen::Vector2d& centre, double radius, int count)
{
    Points out;
    for (int i = 0; i < count; ++i) {
        const double a = 2.0 * PI * i / count;
        out.emplace_back(centre + radius * Eigen::Vector2d(std::cos(a), std::sin(a)));
    }
    return out;
}

Points shifted(Points p, const Eigen::Vector2d& by)
{
    for (Eigen::Vector2d& v : p) v += by;
    return p;
}

/// Directory with a random name, tests can run at the same time.
struct Workspace {
    std::filesystem::path root = std::filesystem::temp_directory_path()
                               / ("loki_crust_load_" + std::to_string(std::random_device{}()));
    DeformationAppConfig  cfg;

    explicit Workspace(const nlohmann::json& load, const std::string& axes = "en")
    {
        std::filesystem::create_directories(root / "INPUT");
        cfg.workspace    = root;
        cfg.csvDir       = root / "OUTPUT" / "CSV";
        cfg.protocolsDir = root / "OUTPUT" / "PROTOCOLS";
        std::filesystem::create_directories(cfg.csvDir);
        cfg.deformation = DeformationConfigLoader::parse(
            {{"task", "load"}, {"plane_axes", axes}, {"load", load}});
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

TEST_CASE("PREM has the mass, the gravity and the density of the Earth", "[geodesy][load]")
{
    const EarthModel e = preliminaryEarth();
    CHECK_THAT(e.mass(), WithinRel(5.974e24, 1.0e-3));
    CHECK_THAT(e.surfaceGravity(), WithinAbs(9.82, 0.01));
    CHECK(e.fluidLayers() == 2);
    // Gravity at the core boundary, table II of the PREM paper: 10.6823 m/s^2.
    CHECK_THAT(e.at(1, 3480.0e3).gravity, WithinAbs(10.682, 0.01));
    // Pressure is not used, but the bulk modulus there is: 644.1 GPa.
    const EarthProperties p = e.at(1, 3480.0e3);
    CHECK(p.mu == 0.0);
    CHECK_THAT(p.lambda, WithinRel(644.1e9, 1.0e-3));
}

TEST_CASE("Load Love numbers agree with a published table for PREM", "[geodesy][load]")
{
    // Load_Love2_CE.dat of gravity-toolkit (MIT licence), centre of mass of the solid Earth.
    // It uses G about 0.03 % smaller, hence the tolerance.
    struct Row { int n; double h, l; };
    const std::vector<Row> table{
        {1, -0.2858777580, 0.1039182063},     {2, -0.9915810331, 0.02353293958},
        {3, -1.050767745, 0.07014846821},     {5, -1.086317605, 0.04635490492},
        {9, -1.354734845, 0.02976799724},     {1024, -5.907759788, 0.001648534622}};
    const EarthModel e = preliminaryEarth();
    for (const Row& r : table) {
        const LoadLove love = loadLoveNumber(e, r.n);
        INFO("degree " << r.n);
        CHECK_THAT(love.h, WithinRel(r.h, 1.5e-3));
        CHECK_THAT(love.nl / r.n, WithinRel(r.l, 2.5e-3));
    }
    // Uniform load, Han and Wahr (1995): -0.13273.
    CHECK_THAT(loadLoveNumber(e, 0).h, WithinAbs(-0.1327, 1.0e-3));
    CHECK_THROWS_AS(loadLoveNumber(e, -1), DataException);
}

TEST_CASE("Movements around a point load agree with the tables of Farrell (1972)", "[geodesy][load]")
{
    // Table A2, Gutenberg-Bullen Earth: degree, h, n l. The limits are those of the last degree.
    LoveTable love;
    love.radius  = 6371.0e3;
    love.mass    = 5.976e24;
    love.hLimit  = -4.956;
    love.nlLimit = 1.657;
    love.rows    = {{0, -0.132, 0.0},     {1, -0.290, 0.113},    {2, -1.001, 0.059},    {3, -1.052, 0.223},
                    {4, -1.053, 0.247},   {5, -1.088, 0.243},    {6, -1.147, 0.245},    {8, -1.291, 0.269},
                    {10, -1.433, 0.303},  {18, -1.893, 0.452},   {32, -2.379, 0.680},   {56, -2.753, 0.878},
                    {100, -3.058, 0.973}, {180, -3.474, 1.023},  {325, -4.107, 1.212},  {550, -4.629, 1.460},
                    {1000, -4.906, 1.623}, {1800, -4.953, 1.656}, {3000, -4.954, 1.657}, {10000, -4.956, 1.657}};
    const LoadGreen g(love);
    // Table A3: distance [deg], movement up and away from 1 kg, times 10^12 a angle. Farrell had
    // Love numbers of more degrees and digits, hence the tolerance.
    struct Row { double deg, up, away; };
    for (const Row& r : std::vector<Row>{{0.0001, -33.64, -11.25}, {0.01, -32.75, -11.24}, {0.06, -28.44, -10.90},
             {0.1, -25.41, -10.36}, {0.25, -18.36, -8.024}, {0.6, -14.41, -6.150}, {1.0, -13.01, -5.997},
             {2.5, -8.519, -4.388}, {6.0, -4.660, -2.156}, {20.0, -2.619, -1.386}, {40.0, -0.292, -0.926},
             {60.0, 1.676, -0.326}, {90.0, 1.643, -0.555}, {150.0, -4.476, -1.540}, {180.0, -6.663, 0.0}}) {
        INFO("distance " << r.deg << " deg");
        const double       angle = r.deg * PI / 180.0;
        const double       unit  = 1.0e12 * love.radius * angle;
        const LoadResponse m     = g.point(angle);
        CHECK_THAT(m.vertical * unit, WithinAbs(r.up, 0.02));
        CHECK_THAT(m.horizontal * unit, WithinAbs(r.away, 0.015));
    }
}

TEST_CASE("A small load on a uniform Earth is the flat elastic ground", "[geodesy][load]")
{
    // One rock from the surface to the core.
    EarthLayer core{3480.0e3, {11000.0}, {9000.0}, {}};
    EarthLayer rock{6371.0e3, {3300.0}, {8000.0}, {4500.0}};
    const EarthModel      e({core, rock});
    const EarthProperties p  = e.at(1, e.radius());
    const double          nu = 0.5 * p.lambda / (p.lambda + p.mu);
    const double          E  = 2.0 * p.mu * (1.0 + nu);
    const LoadGreen       g(loadLoveTable(e));
    const double          mass = 1.0e4, pressure = mass * e.surfaceGravity(), radius = 100.0;

    // Boussinesq: centre of a circle 2 (1 - nu^2) p R / E, edge 4 / pi (1 - nu^2) p R / E,
    // horizontal movement at the edge (1 + nu) (1 - 2 nu) p R / (2 E) to the centre.
    const Points          c      = circle({0.0, 0.0}, radius, 2000);
    const Eigen::Vector3d centre = loadMovement(c, mass, g);
    CHECK_THAT(centre.z(), WithinRel(-2.0 * (1.0 - nu * nu) * pressure * radius / E, 1.0e-3));
    CHECK_THAT(centre.head<2>().norm(), WithinAbs(0.0, 1.0e-12));
    const Eigen::Vector3d edge = loadMovement(shifted(c, {-radius, 0.0}), mass, g);
    CHECK_THAT(edge.z(), WithinRel(-4.0 / PI * (1.0 - nu * nu) * pressure * radius / E, 2.0e-3));
    CHECK_THAT(edge.x(), WithinRel(-(1.0 + nu) * (1.0 - 2.0 * nu) * pressure * radius / (2.0 * E), 3.0e-3));
    CHECK_THAT(edge.y(), WithinAbs(0.0, 1.0e-9));
}

TEST_CASE("A distant load acts as a point and areas can be added", "[geodesy][load]")
{
    const Points          square{{-50.0, -50.0}, {50.0, -50.0}, {50.0, 50.0}, {-50.0, 50.0}};
    const Eigen::Vector2d to(30.0e3, 40.0e3);
    const double          mass  = 2.0e4;
    const Eigen::Vector3d m     = loadMovement(shifted(square, to), mass, green());
    const LoadResponse    point = green().point(to.norm() / green().radius());
    CHECK_THAT(m.z(), WithinRel(point.vertical * mass * 1.0e4, 1.0e-5));
    CHECK_THAT(m.x(), WithinRel(-point.horizontal * mass * 1.0e4 * 0.6, 1.0e-5));
    CHECK_THAT(m.y(), WithinRel(-point.horizontal * mass * 1.0e4 * 0.8, 1.0e-5));
    CHECK(m.z() < 0.0);
    CHECK(m.x() > 0.0);         // toward the load

    // Both ways of integration agree: a whole near square, and its small parts that are distant.
    Eigen::Vector3d parts16 = Eigen::Vector3d::Zero();
    for (int i = 0; i < 16; ++i) {
        const Eigen::Vector2d corner(300.0 + 25.0 * (i % 4), 100.0 + 25.0 * (i / 4));
        parts16 += loadMovement(shifted({{0.0, 0.0}, {25.0, 0.0}, {25.0, 25.0}, {0.0, 25.0}}, corner), mass, green());
    }
    const Eigen::Vector3d near16 = loadMovement(shifted(square, {350.0, 150.0}), mass, green());
    CHECK_THAT((near16 - parts16).norm(), WithinAbs(0.0, 1.0e-5 * near16.norm()));

    // An L shape seen from inside, from a vertex and from a side; its two rectangles.
    const Points shape{{0.0, 0.0}, {4000.0, 0.0}, {4000.0, 1000.0}, {1000.0, 1000.0}, {1000.0, 3000.0}, {0.0, 3000.0}};
    const Points low{{0.0, 0.0}, {4000.0, 0.0}, {4000.0, 1000.0}, {0.0, 1000.0}};
    const Points high{{0.0, 1000.0}, {1000.0, 1000.0}, {1000.0, 3000.0}, {0.0, 3000.0}};
    for (const Eigen::Vector2d& at : {Eigen::Vector2d(500.0, 700.0), Eigen::Vector2d(1000.0, 1000.0),
                                      Eigen::Vector2d(2000.0, 0.0), Eigen::Vector2d(-3000.0, 5000.0)}) {
        const Eigen::Vector3d whole = loadMovement(shifted(shape, -at), mass, green());
        const Eigen::Vector3d parts = loadMovement(shifted(low, -at), mass, green())
                                    + loadMovement(shifted(high, -at), mass, green());
        CHECK_THAT((whole - parts).norm(), WithinAbs(0.0, 1.0e-6 * whole.norm()));
        // The direction of the vertices does not matter, a removed load has the other sign.
        const Points reversed(shape.rbegin(), shape.rend());
        CHECK_THAT((whole - loadMovement(shifted(reversed, -at), mass, green())).norm(), WithinAbs(0.0, 1.0e-12));
        CHECK_THAT((whole + loadMovement(shifted(shape, -at), -mass, green())).norm(), WithinAbs(0.0, 1.0e-12));
    }
    CHECK_THROWS_AS(loadMovement({{0.0, 0.0}, {1.0, 0.0}}, mass, green()), DataException);
}

TEST_CASE("The same load in a plane, in S-JTSK axes and in degrees", "[geodesy][load]")
{
    Workspace plane({{"file", "lake.csv"}, {"points_file", "p.csv"}, {"map_points", 5}});
    plane.write("lake.csv", "# comment\nlake;1000;2000;20\nlake;3000;2000\nlake;3000;5000\nlake;1000;5000\n"
                            "island;1500;2500;-20;1000\nisland;1600;2500\nisland;1600;2600\n");
    plane.write("p.csv", "A;900;1900\nB;2000;3000\n");
    const CrustLoadData   data = loadCrustLoads(plane.cfg);
    const CrustLoadResult a    = CrustLoadAnalyzer(plane.cfg).run(data);
    CHECK_THAT(a.mass, WithinRel(20.0e3 * (6.0e6 - 5.0e3), 1.0e-12));
    REQUIRE(a.movements.size() == 2);
    CHECK(a.movements[1].z() < a.movements[0].z());
    CHECK(a.movements[0].x() > 0.0);
    CHECK(a.movements[0].y() > 0.0);
    CHECK(a.map.size() == a.mapMovements.size());
    for (const char* name : {"sites", "map", "outline", "distance"}) {
        CHECK(std::filesystem::exists(plane.cfg.csvDir / ("deformation_lake_" + std::string(name) + ".csv")));
    }
    CHECK(std::filesystem::exists(plane.cfg.protocolsDir / "deformation_lake_protocol.txt"));

    Workspace turned({{"file", "lake.csv"}, {"points_file", "p.csv"}, {"map_points", 5}}, "yx");
    turned.write("lake.csv", "lake;-1000;-2000;20\nlake;-3000;-2000\nlake;-3000;-5000\nlake;-1000;-5000\n"
                             "island;-1500;-2500;-20\nisland;-1600;-2500\nisland;-1600;-2600\n");
    turned.write("p.csv", "A;-900;-1900\nB;-2000;-3000\n");
    const CrustLoadResult b = CrustLoadAnalyzer(turned.cfg).estimate(loadCrustLoads(turned.cfg));
    CHECK_THAT(b.movements[0].x(), WithinRel(-a.movements[0].x(), 1.0e-9));
    CHECK_THAT(b.movements[0].z(), WithinRel(a.movements[0].z(), 1.0e-9));

    // On the equator across the date line; one degree of latitude 110574 m, of longitude 111320 m.
    const auto degrees = [](const std::string& name, double x, double y, const std::string& rest) {
        std::string lon = std::to_string(179.98 + x / 111319.4908);
        if (std::stod(lon) > 180.0) lon = std::to_string(std::stod(lon) - 360.0);
        return name + ";" + std::to_string((y - 3500.0) / 110574.2758) + ";" + lon + rest + "\n";
    };
    Workspace earth({{"file", "lake.csv"}, {"points_file", "p.csv"}, {"map_points", 5},
                     {"coordinates", "geodetic"}});
    earth.write("lake.csv", degrees("lake", 1000, 2000, ";20") + degrees("lake", 3000, 2000, "")
                            + degrees("lake", 3000, 5000, "") + degrees("lake", 1000, 5000, "")
                            + degrees("island", 1500, 2500, ";-20") + degrees("island", 1600, 2500, "")
                            + degrees("island", 1600, 2600, ""));
    earth.write("p.csv", degrees("A", 900, 1900, "") + degrees("B", 2000, 3000, ""));
    const CrustLoadResult c = CrustLoadAnalyzer(earth.cfg).estimate(loadCrustLoads(earth.cfg));
    for (std::size_t i = 0; i < 2; ++i) {
        CHECK_THAT((c.movements[i] - a.movements[i]).norm(), WithinAbs(0.0, 1.0e-3 * a.movements[i].norm()));
    }
    CHECK_THAT(c.mass, WithinRel(a.mass, 1.0e-3));
}

TEST_CASE("Own upper layers replace PREM", "[geodesy][load]")
{
    Workspace w({{"file", "a.csv"}, {"crust_file", "crust.csv"}});
    w.write("a.csv", "a;0;0;1\na;100;0\na;0;100\n");
    w.write("crust.csv", "2;2300;4.0;2.2\n13;2600;5.8;3.2\n");
    const EarthModel soft = loadCrustLoads(w.cfg).earth;
    CHECK_THAT(soft.radius(), WithinAbs(6371.0e3, 1.0e-6));
    CHECK_THAT(soft.bottom(soft.layers().size() - 1), WithinAbs(6369.0e3, 1.0e-6));
    CHECK_THAT(soft.bottom(soft.layers().size() - 2), WithinAbs(6356.0e3, 1.0e-6));
    // Near the load the softer rock decides, far from it nothing changes.
    const LoadGreen g(loadLoveTable(soft));
    const auto      ratio = [&](double metres) {
        const double angle = metres / g.radius();
        return g.point(angle).vertical / green().point(angle).vertical;
    };
    CHECK_THAT(ratio(1.0), WithinRel(loadLoveTable(soft).hLimit / loadLoveTable(preliminaryEarth()).hLimit, 2.0e-3));
    CHECK(ratio(1.0) > 2.0);
    CHECK_THAT(ratio(500.0e3), WithinAbs(1.0, 0.01));

    const EarthLayer rock{6371.0e3, {3300.0}, {8000.0}, {4500.0}};
    const EarthLayer water{6371.0e3, {1000.0}, {1500.0}, {}};
    EarthLayer       below = rock;
    below.top              = 6300.0e3;
    CHECK_THROWS_AS(EarthModel({below, water}), DataException);
    CHECK_THROWS_AS(EarthModel({rock, below}), DataException);
    CHECK_THROWS_AS(EarthModel(std::vector<EarthLayer>{}), DataException);
    below.vp = {5000.0};
    CHECK_THROWS_AS(EarthModel({below, rock}), DataException);
    // A few metres of soil would need Love numbers of millions of degrees.
    w.write("crust.csv", "0.002;1800;0.8;0.3\n");
    CHECK_THROWS_AS(loadLoveTable(loadCrustLoads(w.cfg).earth), AlgorithmException);
}

TEST_CASE("Wrong files and settings of the load are refused", "[geodesy][load]")
{
    Workspace  w({{"file", "a.csv"}});
    const auto fails = [&](const std::string& text) {
        w.write("a.csv", text);
        CHECK_THROWS_AS(loadCrustLoads(w.cfg), LOKIException);
    };
    fails("");
    fails("a;0;0;1\na;100;0\n");                                    // two vertices
    fails("a;0;0\na;100;0\na;0;100\n");                             // no height
    fails("a;0;0;1\na;100;0;2\na;0;100\n");                         // two heights
    fails("a;0;0;1;-5\na;100;0\na;0;100\n");                        // density
    fails("a;0;0;1\na;100;100\na;100;0\na;0;100\n");                // crossed sides
    fails("a;0;0;1\na;100;0\nb;0;0;1\na;0;100\n");                  // not in one block
    fails("a;0;0;1\na;x;0\na;0;100\n");
    w.write("a.csv", "a;0;0;1\na;100;0\na;0;100\na;0;0\n");         // closed explicitly
    CHECK(loadCrustLoads(w.cfg).loads[0].vertices.size() == 3);
    w.write("a.csv", "a;0;0;1\na;6000000;0\na;0;100\n");
    CHECK_THROWS_AS(CrustLoadAnalyzer(w.cfg).estimate(loadCrustLoads(w.cfg)), DataException);

    const auto parse = [](const nlohmann::json& load) {
        return DeformationConfigLoader::parse({{"task", "load"}, {"load", load}});
    };
    CHECK_THROWS_AS(parse(nlohmann::json::object()), ConfigException);
    CHECK_THROWS_AS(parse({{"file", "a"}, {"coordinates", "sphere"}}), ConfigException);
    CHECK_THROWS_AS(parse({{"file", "a"}, {"density", 0}}), ConfigException);
    CHECK_THROWS_AS(parse({{"file", "a"}, {"map_points", 1}}), ConfigException);
    CHECK_THROWS_AS(parse({{"file", "a"}, {"map_margin", -1}}), ConfigException);
    CHECK_THROWS_AS(DeformationConfigLoader::parse({{"task", "mine"}}), ConfigException);
}
