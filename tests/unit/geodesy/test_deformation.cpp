#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <loki/core/exceptions.hpp>
#include <loki/geodesy/deformationAnalyzer.hpp>
#include <loki/geodesy/deformationConfigLoader.hpp>
#include <loki/geodesy/horizontalAnalyzer.hpp>

#include <nlohmann/json.hpp>

#include <cmath>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <numbers>
#include <random>
#include <sstream>
#include <string>
#include <vector>

using namespace loki;
using namespace loki::geodesy;
using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinRel;

namespace {

constexpr double MM  = 1.0e-3;
constexpr double PPM = 1.0e-6;
constexpr double DEG = std::numbers::pi / 180.0;

using Points = std::vector<Eigen::Vector2d>;

Points area()
{
    return {{480000.0, 5390000.0}, {480900.0, 5390050.0}, {480450.0, 5390400.0}, {479950.0, 5390850.0},
            {480950.0, 5390900.0}, {480500.0, 5391200.0}, {481300.0, 5390500.0}};
}

Eigen::MatrixXd same(std::size_t n, double sigma)
{
    const auto size = static_cast<Eigen::Index>(2 * n);
    return sigma * sigma * Eigen::MatrixXd::Identity(size, size);
}

/// Clockwise rotation about the origin, scale and shift.
Points transformed(const Points& p, double rotation, double scale, const Eigen::Vector2d& shift)
{
    Eigen::Matrix2d m;
    m << std::cos(rotation), std::sin(rotation), -std::sin(rotation), std::cos(rotation);
    Points out;
    for (const Eigen::Vector2d& x : p) {
        out.emplace_back((1.0 + scale) * (m * (x - p[0])) + p[0] + shift);
    }
    return out;
}

void addNoise(Points& p, double sigma, std::mt19937& gen)
{
    std::normal_distribution<double> noise(0.0, sigma);
    for (Eigen::Vector2d& x : p) {
        x.x() += noise(gen);
        x.y() += noise(gen);
    }
}

std::vector<std::size_t> allOf(const Points& p)
{
    std::vector<std::size_t> out(p.size());
    for (std::size_t i = 0; i < out.size(); ++i) out[i] = i;
    return out;
}

/// Movements of a homogeneous deformation with the gradient g.
Points movementsOf(const Points& p, const Eigen::Matrix2d& g)
{
    Points out;
    for (const Eigen::Vector2d& x : p) out.emplace_back(g * (x - p[2]) + Eigen::Vector2d(0.1, -0.2));
    return out;
}

} // namespace

TEST_CASE("deformation: points in one system are tested one by one", "[deformation]")
{
    const Points first = area();
    Points       second = first;
    second[3] += Eigen::Vector2d(6.0, 8.0) * MM;
    const EpochComparison e = compareEpochs(first, second, same(7, 1.0 * MM), same(7, 2.0 * MM), {});
    for (std::size_t p = 0; p < 7; ++p) {
        CHECK(e.points[p].status == (p == 3 ? PointStatus::MOVED : PointStatus::UNCLEAR));
    }
    CHECK(e.removed == std::vector<std::size_t>{3});
    CHECK_THAT(e.points[3].covariance(0, 0), WithinRel(5.0 * MM * MM, 1e-12));
    // chi-square with 2 degrees of freedom: exp(-x / 2)
    CHECK_THAT(e.points[3].pValue, WithinRel(std::exp(-0.5 * 100.0 / 5.0), 1e-6));
    CHECK_THAT(e.congruence.statistic, WithinRel(20.0, 1e-6));
    CHECK(e.congruence.dimension == 14);
    CHECK_THAT(e.stable.pValue, WithinAbs(1.0, 1e-9));
}

TEST_CASE("deformation: systems are fitted to the stable points", "[deformation]")
{
    const Points first = area();
    const double rotation = 0.02;       // far too large for a linear transformation
    for (const EpochDatum datum : {EpochDatum::SHIFT, EpochDatum::RIGID, EpochDatum::SIMILARITY}) {
        const double turn   = datum == EpochDatum::SHIFT ? 0.0 : rotation;
        const double scale  = datum == EpochDatum::SIMILARITY ? 5.0 * PPM : 0.0;
        Points       ground = first;
        ground[4] += Eigen::Vector2d(0.030, -0.050);
        const Points    second = transformed(ground, turn, scale, {12.0, -3.0});
        EpochSettings   settings;
        settings.datum = datum;
        const EpochComparison e = compareEpochs(first, second, same(7, MM), same(7, MM), settings);
        CHECK(e.stableFound);
        CHECK(e.removed == std::vector<std::size_t>{4});
        for (std::size_t p = 0; p < 7; ++p) {
            CHECK(e.points[p].status == (p == 4 ? PointStatus::MOVED : PointStatus::STABLE));
            const Eigen::Vector2d wanted = p == 4 ? Eigen::Vector2d(0.030, -0.050) : Eigen::Vector2d(0.0, 0.0);
            CHECK((e.points[p].movement - wanted).norm() < 2.0e-6);
        }
        CHECK_THAT(e.datum(2), WithinAbs(turn, 1e-9));
        CHECK_THAT(e.datum(3), WithinAbs(scale, 1e-8));
    }
}

TEST_CASE("deformation: movements and tests agree with a simulation", "[deformation]")
{
    constexpr int   RUNS   = 4000;
    constexpr double SIGMA = 2.0 * MM;
    std::mt19937    gen(8);
    const Points    first = area();
    EpochSettings   settings;
    settings.datum        = EpochDatum::RIGID;
    settings.significance = 0.05;
    settings.reference    = {0, 1, 2, 3, 4, 5};        // point 6 is only watched
    double          congruence = 0.0, watched = 0.0, detected = 0.0, trace = 0.0;
    const EpochComparison plan = compareEpochs(first, first, same(7, SIGMA), same(7, SIGMA), settings);
    // The worst direction for a movement is the longer axis of the error ellipse.
    const Eigen::SelfAdjointEigenSolver<Eigen::Matrix2d> axes(plan.points[6].covariance);
    const Eigen::Vector2d hidden = plan.points[6].detectable * axes.eigenvectors().col(1);
    for (int k = 0; k < RUNS; ++k) {
        Points a = first;
        Points b = first;
        addNoise(a, SIGMA, gen);
        addNoise(b, SIGMA, gen);
        const EpochComparison e = compareEpochs(a, b, same(7, SIGMA), same(7, SIGMA), settings);
        congruence += e.congruence.pValue < settings.significance ? 1.0 / RUNS : 0.0;
        if (e.removed.empty()) {
            watched += e.points[6].status == PointStatus::MOVED ? 1.0 / RUNS : 0.0;
            trace   += e.points[6].movement.squaredNorm() / RUNS;
        }
        b[6] += hidden;
        detected += compareEpochs(a, b, same(7, SIGMA), same(7, SIGMA), settings).points[6].status
                            == PointStatus::MOVED ? 1.0 / RUNS : 0.0;
    }
    CHECK_THAT(congruence, WithinAbs(0.05, 0.012));
    CHECK_THAT(watched, WithinAbs(0.05 * 0.95, 0.012));
    CHECK_THAT(trace, WithinRel(0.95 * plan.points[6].covariance.trace(), 0.06));
    CHECK_THAT(detected, WithinAbs(0.80, 0.025));
}

TEST_CASE("deformation: no stable group", "[deformation]")
{
    std::mt19937  gen(3);
    const Points  first  = area();
    Points        second = first;
    addNoise(second, 0.5, gen);
    EpochSettings settings;
    settings.datum = EpochDatum::RIGID;
    const EpochComparison e = compareEpochs(first, second, same(7, MM), same(7, MM), settings);
    CHECK_FALSE(e.stableFound);
    CHECK(e.removed.empty());
    for (const PointMovement& m : e.points) CHECK(m.status != PointStatus::STABLE);
}

TEST_CASE("deformation: wrong epochs", "[deformation]")
{
    const Points  first = area();
    EpochSettings settings;
    CHECK_THROWS_AS(compareEpochs({}, {}, Eigen::MatrixXd(), Eigen::MatrixXd(), settings), DataException);
    CHECK_THROWS_AS(compareEpochs(first, first, same(7, MM), same(6, MM), settings), DataException);

    Eigen::MatrixXd c = same(7, MM);
    c.topLeftCorner<2, 2>().setZero();
    EpochComparison e = compareEpochs(first, first, c, c, settings);
    CHECK(e.points[0].status == PointStatus::FIXED);
    CHECK(std::isnan(e.points[0].pValue));
    Points moved = first;
    moved[0].x() += 0.01;
    CHECK_THROWS_AS(compareEpochs(first, moved, c, c, settings), DataException);
    settings.datum = EpochDatum::RIGID;
    CHECK_THROWS_AS(compareEpochs(first, first, c, c, settings), DataException);
    settings.reference = {0, 1};
    CHECK_THROWS_AS(compareEpochs(first, first, same(7, MM), same(7, MM), settings), DataException);
}

TEST_CASE("strain: exact deformations", "[deformation]")
{
    const Points p = area();
    SECTION("extension in a known direction")
    {
        // 30 ppm in the bearing 30 deg, -10 ppm across, clockwise rotation 5e-6
        const Eigen::Vector2d a(std::sin(30.0 * DEG), std::cos(30.0 * DEG));
        const Eigen::Vector2d b(a.y(), -a.x());
        Eigen::Matrix2d       g = 30.0 * PPM * a * a.transpose() - 10.0 * PPM * b * b.transpose();
        g(0, 1) += 5.0e-6;
        g(1, 0) -= 5.0e-6;
        const StrainEstimate s = estimateStrain(p, movementsOf(p, g), same(7, MM), allOf(p), 0.01, 0);
        CHECK_THAT(s.largest.value, WithinRel(30.0 * PPM, 1e-8));
        CHECK_THAT(s.smallest.value, WithinRel(-10.0 * PPM, 1e-8));
        CHECK_THAT(s.bearing.value, WithinRel(30.0 * DEG, 1e-8));
        CHECK_THAT(s.dilatation.value, WithinRel(20.0 * PPM, 1e-8));
        CHECK_THAT(s.shear.value, WithinRel(40.0 * PPM, 1e-8));
        CHECK_THAT(s.rotation.value, WithinRel(5.0e-6, 1e-8));
        CHECK(s.dof == 8);
        CHECK_FALSE(s.scaled);
        CHECK_THAT(s.homogeneityPValue, WithinAbs(1.0, 1e-9));

        const auto triangles = triangleStrains(p, movementsOf(p, g), same(7, MM), 10.0 * DEG, 0);
        REQUIRE(triangles.size() >= 6);
        for (const TriangleStrain& t : triangles) {
            CHECK_THAT(t.strain.largest.value, WithinRel(30.0 * PPM, 1e-8));
            CHECK_THAT(t.strain.bearing.value, WithinRel(30.0 * DEG, 1e-8));
            CHECK(std::isnan(t.strain.sigma0));
        }
        CHECK(triangleStrains(p, movementsOf(p, g), same(7, MM), 59.0 * DEG, 0).empty());
    }
    SECTION("the same extension everywhere has no direction")
    {
        const Eigen::Matrix2d g = 7.0 * PPM * Eigen::Matrix2d::Identity();
        const StrainEstimate  s = estimateStrain(p, movementsOf(p, g), same(7, MM), allOf(p), 0.01, 0);
        CHECK_THAT(s.dilatation.value, WithinRel(14.0 * PPM, 1e-8));
        CHECK(std::isnan(s.bearing.sigma));
    }
    SECTION("points on a line")
    {
        const Points line{{0.0, 0.0}, {10.0, 10.0}, {30.0, 30.0}};
        CHECK_THROWS_AS(estimateStrain(line, line, same(3, MM), allOf(line), 0.01, 0), DataException);
        CHECK_THROWS_AS(estimateStrain(p, p, same(7, MM), {0, 1}, 0.01, 0), DataException);
        CHECK(triangleStrains(line, line, same(3, MM), 1.0 * DEG, 0).empty());
    }
}

TEST_CASE("strain: accuracy agrees with a simulation", "[deformation]")
{
    constexpr int   RUNS = 5000;
    std::mt19937    gen(5);
    const Points    p = area();
    Eigen::Matrix2d g;
    g << 20.0 * PPM, 6.0 * PPM, -9.0 * PPM, -15.0 * PPM;
    const Points          exact = movementsOf(p, g);
    const StrainEstimate  plan  = estimateStrain(p, exact, same(7, MM), allOf(p), 0.01, 0);
    using Member = StrainValue StrainEstimate::*;
    const std::vector<Member> members{&StrainEstimate::largest, &StrainEstimate::smallest,
                                      &StrainEstimate::bearing, &StrainEstimate::dilatation,
                                      &StrainEstimate::shear, &StrainEstimate::rotation};
    std::vector<double> squares(members.size(), 0.0);
    double              alarms = 0.0, uneven = 0.0;
    for (int k = 0; k < RUNS; ++k) {
        Points m = exact;
        addNoise(m, MM, gen);
        const StrainEstimate s = estimateStrain(p, m, same(7, MM), allOf(p), 0.05, 0);
        for (std::size_t i = 0; i < members.size(); ++i) {
            squares[i] += std::pow((s.*members[i]).value - (plan.*members[i]).value, 2) / RUNS;
        }
        uneven += s.homogeneityPValue < 0.05 ? 1.0 / RUNS : 0.0;
        Points calm(p.size(), Eigen::Vector2d::Zero());
        addNoise(calm, MM, gen);
        // The significance 0 keeps the known accuracy.
        alarms += estimateStrain(p, calm, same(7, MM), allOf(p), 0.0, 0).pValue < 0.05 ? 1.0 / RUNS : 0.0;
    }
    for (std::size_t i = 0; i < members.size(); ++i) {
        CHECK_THAT(std::sqrt(squares[i]), WithinRel((plan.*members[i]).sigma, 0.04));
    }
    CHECK_THAT(alarms, WithinAbs(0.05, 0.011));
    CHECK_THAT(uneven, WithinAbs(0.05, 0.011));
}

// -----------------------------------------------------------------------------
//  Files and configuration
// -----------------------------------------------------------------------------

namespace {

/// Own directory of every test case, they can run at the same time.
class Workspace {
public:
    Workspace() : m_root(std::filesystem::temp_directory_path()
                         / ("loki_test_deformation_" + std::to_string(std::random_device{}())))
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

    template <typename Config>
    [[nodiscard]] Config config() const
    {
        Config cfg;
        cfg.workspace    = m_root;
        cfg.csvDir       = m_root / "OUTPUT" / "CSV";
        cfg.protocolsDir = m_root / "OUTPUT" / "PROTOCOLS";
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

TEST_CASE("deformation files: tables with coordinates", "[deformation]")
{
    const Workspace w;
    w.write("a.csv", "# comment\nA;0;0;2;2\nB;1000;0;2;3;0.5\nC;0;1000;2;2\nOLD;5;5;1;1\n");
    w.write("b.csv", "C;0;1000;1;1\nNEW;7;7;1;1\nB;1000.050;0;1;1\nA;0;0;1;1\n");
    DeformationAppConfig cfg = w.config<DeformationAppConfig>();
    cfg.deformation.epoch1.file = "a.csv";
    cfg.deformation.epoch2.file = "b.csv";
    const DeformationData d = loadEpochs(cfg);
    CHECK(d.ids == std::vector<std::string>{"A", "B", "C"});
    CHECK(d.onlyFirst == std::vector<std::string>{"OLD"});
    CHECK(d.onlySecond == std::vector<std::string>{"NEW"});
    CHECK_THAT(d.covariance1(2, 3), WithinAbs(3.0 * MM * MM, 1e-15));
    CHECK_THAT(d.second[1].x(), WithinAbs(1000.050, 1e-9));
    CHECK(d.dof == 0);
    CHECK(d.dataset == "b");

    const DeformationResult r = DeformationAnalyzer(cfg).run(d);
    REQUIRE(r.strain);
    CHECK_THAT(r.strain->largest.value, WithinRel(50.0 * PPM, 1e-6));
    CHECK_THAT(r.strain->bearing.value, WithinRel(90.0 * DEG, 1e-6));
    CHECK(r.triangles.size() == 1);
    CHECK(std::filesystem::exists(cfg.csvDir / "deformation_b_points.csv"));
    CHECK(std::filesystem::exists(cfg.csvDir / "deformation_b_strain.csv"));
    CHECK(std::filesystem::exists(cfg.protocolsDir / "deformation_b_protocol.txt"));

    cfg.deformation.referencePoints = {"OLD"};
    CHECK_THROWS_AS(DeformationAnalyzer(cfg).estimate(d), ConfigException);
    cfg.deformation.referencePoints.clear();

    w.write("b.csv", "A;0;0;1;1\nB;1000;0;1;1\n");      // two points have no strain
    const DeformationResult two = DeformationAnalyzer(cfg).run(loadEpochs(cfg));
    CHECK_FALSE(two.strain);
    CHECK_FALSE(std::filesystem::exists(cfg.csvDir / "deformation_b_strain.csv"));

    for (const char* wrong : {"A;0;0\n", "A;0;0;1;0\n", "A;0;0;1;1;1\n", "A;0;x;1;1\n",
                              "A;0;0;1;1;0;5\n", ";0;0;1;1\n"}) {
        w.write("b.csv", wrong);
        CHECK_THROWS_AS(loadEpochs(cfg), ParseException);
    }
    for (const char* wrong : {"A;0;0;1;1\nA;0;0;1;1\n", "Z;0;0;1;1\n", "# nothing\n"}) {
        w.write("b.csv", wrong);
        CHECK_THROWS_AS(loadEpochs(cfg), DataException);
    }
    cfg.deformation.epoch2.file = "missing.csv";
    CHECK_THROWS_AS(loadEpochs(cfg), FileNotFoundException);
}

TEST_CASE("deformation files: two free networks from loki_network", "[deformation]")
{
    const Workspace  w;
    std::mt19937     gen(12);
    std::normal_distribution<double> noise(0.0, 1.0);
    const Points     truth = area();
    NetworkAppConfig net   = w.config<NetworkAppConfig>();
    net.network.type             = "horizontal";
    net.network.horizontal.datum = "free";
    net.network.points.file      = "points.csv";
    std::string points;
    for (std::size_t p = 0; p < truth.size(); ++p) {
        points += "P" + std::to_string(p) + ";new;" + std::to_string(truth[p].x()) + ";"
                  + std::to_string(truth[p].y()) + "\n";
    }
    w.write("points.csv", points);
    for (int epoch = 1; epoch <= 2; ++epoch) {
        Points ground = truth;
        if (epoch == 2) ground[5] += Eigen::Vector2d(0.0, 0.040);
        std::ostringstream text;
        text << std::fixed << std::setprecision(5);
        for (std::size_t a = 0; a < truth.size(); ++a) {
            for (std::size_t b = 0; b < truth.size(); ++b) {
                if (a == b) continue;
                const Eigen::Vector2d d = ground[b] - ground[a];
                const double          t = std::atan2(d.x(), d.y()) * 200.0 / std::numbers::pi;
                text << "direction;P" << a << ";P" << b << ";" << t + 500.0 + noise(gen) * 1e-3 << ";1\n";
                if (a < b) text << "distance;P" << a << ";P" << b << ";" << d.norm() + 0.002 * noise(gen) << ";2\n";
            }
        }
        const std::string name = "e" + std::to_string(epoch) + ".csv";
        w.write(name, text.str());
        net.network.observations.file = name;
        HorizontalAnalyzer(net).run(loadHorizontalNetwork(net));
    }

    DeformationAppConfig cfg = w.config<DeformationAppConfig>();
    cfg.deformation.epoch1.file = "network_e1_positions.csv";       // found among the CSV results
    cfg.deformation.epoch2.file = "network_e2_positions.csv";
    const DeformationData d = loadEpochs(cfg);
    CHECK(d.freeNetwork);
    CHECK(d.dataset == "e2");
    CHECK(d.dof == 2 * (42 + 21 - 14 - 7 + 3));
    const Eigen::VectorXd all = Eigen::VectorXd::Ones(14);
    CHECK(std::abs(all.dot(d.covariance1 * all)) < 1e-12);      // the correlations were read
    CHECK_THROWS_AS(DeformationAnalyzer(cfg).run(d), ConfigException);

    cfg.deformation.datum     = "rigid";
    const DeformationResult r = DeformationAnalyzer(cfg).run(d);
    CHECK(r.epochs.removed == std::vector<std::size_t>{5});
    CHECK_THAT(r.epochs.points[5].movement.y(), WithinAbs(0.040, 0.006));
    CHECK_THAT(r.epochs.points[5].movement.x(), WithinAbs(0.0, 0.006));

    cfg.deformation.planeAxes = "yx";
    CHECK_THROWS_AS(loadEpochs(cfg), DataException);
    cfg.deformation.planeAxes = "en";
    std::filesystem::remove(cfg.csvDir / "network_e2_covariance.csv");
    CHECK(loadEpochs(cfg).covariance2(0, 2) == 0.0);
}

TEST_CASE("deformation config: mistakes are reported", "[deformation]")
{
    const nlohmann::json good = {{"epoch1", {{"file", "a.csv"}}}, {"epoch2", {{"file", "b.csv"}}}};
    CHECK(DeformationConfigLoader::parse(good).datum == "given");
    CHECK_THROWS_AS(DeformationConfigLoader::parse({{"epoch1", {{"file", "a.csv"}}}}), ConfigException);
    const auto refuses = [&good](const char* key, const nlohmann::json& value) {
        nlohmann::json j = good;
        j[key]           = value;
        CHECK_THROWS_AS(DeformationConfigLoader::parse(j), ConfigException);
    };
    refuses("epoch2", {{"file", "b.csv"}, {"delimiter", ";;"}});
    refuses("datum", "free");
    refuses("plane_axes", "xy");
    refuses("significance", 0.0);
    refuses("power", 0.005);
    refuses("confidence_level", 1.0);
    refuses("degrees_of_freedom", -1);
    refuses("min_triangle_angle_deg", 60.0);
}
