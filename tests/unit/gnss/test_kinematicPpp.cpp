#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <loki/gnss/gnssConfig.hpp>
#include <loki/gnss/gnssConfigLoader.hpp>
#include <loki/core/exceptions.hpp>
#include <loki/gnss/gnssProductCatalog.hpp>
#include <loki/gnss/pppFilter.hpp>
#include <loki/gnss/pppSolver.hpp>
#include <loki/gnss/rinexObsParser.hpp>
#include <loki/gnss/sessionMerge.hpp>
#include <loki/gnss/sp3Orbit.hpp>
#include <loki/gnss/troposphere.hpp>
#include <loki/geodesy/coordTransform.hpp>
#include <loki/math/ellipsoid.hpp>

#include <Eigen/Dense>

#include <array>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <memory>
#include <numbers>
#include <string>
#include <vector>

using namespace loki::gnss;
using Catch::Matchers::WithinAbs;

namespace fs = std::filesystem;

namespace {

constexpr double C        = 299792458.0;
constexpr double OMEGA_E  = 7.2921151467e-5;
constexpr int    WEEK     = 2305;
constexpr double SOW0     = 475200.0;  // Friday 12:00 GPST
constexpr int    DOY      = 75;

/// Circular satellite orbit with the Earth-fixed position as a function of time.
struct SimSat {
    int    prn;
    double raan, arg0, incl;

    Eigen::Vector3d at(double t) const
    {
        constexpr double RADIUS = 26560.0e3;
        constexpr double RATE   = 1.4585e-4;
        const double u = arg0 + RATE * (t - SOW0);
        const double l = raan - OMEGA_E * (t - SOW0);
        return RADIUS * Eigen::Vector3d{
            std::cos(l) * std::cos(u) - std::sin(l) * std::sin(u) * std::cos(incl),
            std::sin(l) * std::cos(u) + std::cos(l) * std::sin(u) * std::cos(incl),
            std::sin(u) * std::sin(incl)};
    }
};

std::vector<SimSat> constellation()
{
    constexpr double DEG = std::numbers::pi / 180.0;
    std::vector<SimSat> s;
    for (int plane = 0; plane < 6; ++plane)
        for (int k = 0; k < 5; ++k)
            s.push_back({plane * 5 + k + 1, plane * 60.0 * DEG,
                         (k * 72.0 + plane * 15.0) * DEG, 55.0 * DEG});
    return s;
}

/// Precise orbits every 5 min and zero satellite clocks around the session.
std::shared_ptr<Sp3Orbit> simOrbit(const std::vector<SimSat>& sats)
{
    Sp3File sp3;
    ClkFile clk;
    sp3.interval = 300.0;
    for (int i = -12; i <= 24; ++i) {
        Sp3Epoch e;
        e.time = {WEEK, SOW0 + i * 300.0};
        for (const auto& s : sats) {
            const Eigen::Vector3d p = s.at(e.time.sow) / 1000.0;
            Sp3SatState st;
            st.system = GnssSystem::GPS;
            st.prn    = s.prn;
            st.x = p(0); st.y = p(1); st.z = p(2);
            e.satellites.push_back(st);
            ClkRecord r;
            r.name = (s.prn < 10 ? "G0" : "G") + std::to_string(s.prn);
            r.time = e.time;
            clk.records.push_back(r);
        }
        sp3.epochs.push_back(e);
    }
    return std::make_shared<Sp3Orbit>(std::move(sp3), std::move(clk));
}

constexpr double SPEED_MS = 30.0;

/// Receiver: stands for 60 s, then drives tangentially at 30 m/s.
Eigen::Vector3d receiverAt(double t)
{
    const Eigen::Vector3d p0{3979315.8, 1050312.8, 4857067.3};
    const Eigen::Vector3d east = Eigen::Vector3d{-p0(1), p0(0), 0.0}.normalized();
    return p0 + east * SPEED_MS * std::max(0.0, t - SOW0 - 60.0);
}

struct SimOptions {
    int    nEpochs{600};
    int    outageFrom{-1}, outageTo{-1};  ///< Epochs without any satellite.
    int    jumpAt{-1};                    ///< Epoch of a 1 ms receiver clock jump.
    double clkDrift{0.0};                 ///< Receiver clock drift [s/s].
    double approxOffsetM{0.0};            ///< Error of the header position; < 0 = no header position.
};

/// Noise-free dual-frequency GPS observations. The troposphere has a wet part
/// 5 cm above the prior of the solver.
ObsFile simulate(const std::vector<SimSat>& sats, const SimOptions& opt)
{
    constexpr double F1 = 1575.42e6, F2 = 1227.60e6;
    const auto wgs84 = loki::math::makeEllipsoid(loki::math::EllipsoidModel::WGS84);
    ObsFile obs;
    obs.interval = 1.0;
    if (opt.approxOffsetM >= 0.0) {
        const Eigen::Vector3d a = receiverAt(SOW0);
        obs.receiver.approxX = a(0) + opt.approxOffsetM;
        obs.receiver.approxY = a(1);
        obs.receiver.approxZ = a(2);
    }
    for (int k = 0; k < opt.nEpochs; ++k) {
        ObsEpoch e;
        const double t = SOW0 + k;
        e.time = {WEEK, t};
        const double clk = 1.0e-5 + opt.clkDrift * k + (opt.jumpAt >= 0 && k >= opt.jumpAt ? 1.0e-3 : 0.0);
        const double tTrue = t - clk;
        const Eigen::Vector3d r = receiverAt(tTrue);
        const bool outage = k >= opt.outageFrom && k < opt.outageTo;
        for (const auto& s : sats) {
            if (outage) break;
            double tof = 0.075;
            Eigen::Vector3d p;
            for (int it = 0; it < 5; ++it) {
                const Eigen::Vector3d q = s.at(tTrue - tof);
                const double a = OMEGA_E * tof;
                p = {std::cos(a) * q(0) + std::sin(a) * q(1),
                     -std::sin(a) * q(0) + std::cos(a) * q(1), q(2)};
                tof = (p - r).norm() / C;
            }
            const auto g = loki::geodesy::ecef2geod({r(0), r(1), r(2)}, wgs84);
            const Eigen::Vector3d enu =
                loki::geodesy::ecefEnuRotMat(g.lat, g.lon) * (p - r).normalized();
            const double el = std::asin(enu(2));
            if (el < 0.2) continue;
            const double lat = g.lat * std::numbers::pi / 180.0;
            const double tropo =
                SaastamoinenModel::zhd(lat, g.h)
                    * NiellMappingFunction::hydrostatic(lat, g.h, DOY, el)
                + (SaastamoinenModel::zwd(g.h) + 0.05) * NiellMappingFunction::wet(lat, el);
            // Relativistic path term that the solver adds to the observation.
            const Eigen::Vector3d v = (s.at(tTrue - tof + 1.0) - s.at(tTrue - tof - 1.0)) / 2.0;
            const double range = tof * C + clk * C + tropo
                               + 2.0 * s.at(tTrue - tof).dot(v) / C;
            SatObs so;
            so.system = GnssSystem::GPS;
            so.prn    = s.prn;
            const auto put = [&so](const char* code, double value, bool lli = false) {
                ObsValue o;
                o.value = value;
                o.valid = true;
                o.lli   = lli ? 1 : 0;
                so.obs[code] = o;
            };
            const bool lost = opt.outageTo >= 0 && k == opt.outageTo;
            const double n1 = 1000.0 * s.prn + (k >= opt.outageTo && opt.outageTo >= 0 ? 777.0 : 0.0);
            put("C1C", range);
            put("C2W", range);
            put("L1C", range * F1 / C + n1, lost);
            put("L2W", range * F2 / C - 500.0, lost);
            e.satellites.push_back(std::move(so));
        }
        obs.epochs.push_back(std::move(e));
    }
    return obs;
}

PppSolverConfig kinematicConfig()
{
    PppSolverConfig c;
    c.kinematic   = true;
    c.phaseWindup = false;
    c.elevMaskDeg = 10.0;
    c.filter.qPos = 0.0;
    c.filter.qClk = 1.0e4;
    c.filter.sigmaZtdConstraint  = 0.0;
    c.filter.ambiguityHoldEpochs = 1;
    return c;
}

/// 3D position error of epoch k [m].
double errorAt(const std::vector<PppResult>& r, int k)
{
    const auto& e = r.at(static_cast<std::size_t>(k));
    return (Eigen::Vector3d{e.x, e.y, e.z} - receiverAt(SOW0 + k)).norm();
}

/// Position accuracy expected from noise-free observations [m].
constexpr double MAX_ERROR_M = 0.10;

} // namespace

// -----------------------------------------------------------------------------
//  PppSolver, kinematic
// -----------------------------------------------------------------------------

TEST_CASE("Kinematic PPP follows a moving receiver", "[gnss][kinematic]")
{
    const auto sats = constellation();
    for (const bool combined : {false, true}) {
        PppSolverConfig cfg = kinematicConfig();
        cfg.combined = combined;
        const PppSolver solver(cfg, simOrbit(sats));
        // The header position is 200 km off: it must not matter.
        const auto res = solver.solveAll(simulate(sats, {.approxOffsetM = 2.0e5}), {}, {});

        REQUIRE(res.size() == 600);
        REQUIRE(res.front().valid);
        REQUIRE(res.back().valid);
        CHECK(errorAt(res, 30) < MAX_ERROR_M);    // standing
        CHECK(errorAt(res, 100) < MAX_ERROR_M);   // moving
        CHECK(errorAt(res, 599) < MAX_ERROR_M);
        const auto& r = res[400];
        REQUIRE(r.hasVelocity);
        CHECK_THAT(std::hypot(r.velE, r.velN), WithinAbs(SPEED_MS, 0.05));
        CHECK((r.fwdBwdDiffM >= 0.0) == combined);
    }
}

TEST_CASE("Kinematic PPP starts without a header position", "[gnss][kinematic]")
{
    const auto sats = constellation();
    const PppSolver solver(kinematicConfig(), simOrbit(sats));
    const auto res = solver.solveAll(simulate(sats, {.nEpochs = 60, .approxOffsetM = -1.0}), {}, {});
    REQUIRE(res.front().valid);
    CHECK(errorAt(res, 0) < MAX_ERROR_M);
}

TEST_CASE("Kinematic PPP restarts after an outage", "[gnss][kinematic]")
{
    const auto sats = constellation();
    const PppSolver solver(kinematicConfig(), simOrbit(sats));
    const auto res = solver.solveAll(
        simulate(sats, {.outageFrom = 300, .outageTo = 330}), {}, {});
    CHECK(res[299].valid);
    CHECK_FALSE(res[310].valid);
    REQUIRE(res[330].valid);
    CHECK(errorAt(res, 299) < MAX_ERROR_M);
    CHECK(errorAt(res, 330) < MAX_ERROR_M);
    CHECK(errorAt(res, 599) < MAX_ERROR_M);
}

TEST_CASE("Kinematic PPP survives a receiver clock jump", "[gnss][kinematic]")
{
    const auto sats = constellation();
    const PppSolver solver(kinematicConfig(), simOrbit(sats));
    const auto res = solver.solveAll(simulate(sats, {.jumpAt = 300}), {}, {});
    CHECK(res[300].valid);
    CHECK(errorAt(res, 299) < MAX_ERROR_M);
    CHECK(errorAt(res, 300) < MAX_ERROR_M);
    CHECK(errorAt(res, 500) < MAX_ERROR_M);
    CHECK_THAT(res[500].clkBiasM - res[200].clkBiasM, WithinAbs(1.0e-3 * C, 1.0));
}

TEST_CASE("Kinematic PPP: residuals do not contain the receiver clock drift", "[gnss][kinematic]")
{
    const auto sats = constellation();
    const PppSolver solver(kinematicConfig(), simOrbit(sats));
    // 0.38 us/s is 114 m per epoch, as seen on a free-running receiver clock.
    const auto res = solver.solveAll(simulate(sats, {.clkDrift = 3.8e-7}), {}, {});

    REQUIRE(res.size() == 600);
    double maxCode = 0.0, maxPhase = 0.0;
    std::size_t n = 0;
    for (std::size_t k = 60; k < res.size(); ++k) {
        for (const auto& sr : res[k].satResiduals) {
            maxCode = std::max(maxCode, std::abs(sr.codeResM));
            if (sr.hasPhase) maxPhase = std::max(maxPhase, std::abs(sr.phaseResM));
            ++n;
        }
    }
    REQUIRE(n > 0);
    CHECK(maxCode < 1.0);
    CHECK(maxPhase < 0.05);
    CHECK(errorAt(res, 599) < MAX_ERROR_M);
}

TEST_CASE("Kinematic PPP reports the point below the antenna", "[gnss][kinematic]")
{
    const auto sats = constellation();
    const PppSolver solver(kinematicConfig(), simOrbit(sats));
    ObsFile obs = simulate(sats, {.nEpochs = 60});
    const auto a = solver.solveAll(obs, {}, {});
    obs.receiver.antDeltaH = 3.64;
    const auto b = solver.solveAll(obs, {}, {});
    const Eigen::Vector3d d{a[30].x - b[30].x, a[30].y - b[30].y, a[30].z - b[30].z};
    CHECK_THAT(d.norm(), WithinAbs(3.64, 1.0e-3));
    CHECK(d.dot(receiverAt(SOW0)) > 0.0);
}

// -----------------------------------------------------------------------------
//  Correlated noise
// -----------------------------------------------------------------------------

TEST_CASE("PppFilter: correlated noise keeps sigma independent of the sampling rate",
          "[gnss][kinematic]")
{
    const auto sats = constellation();
    const auto finalSigma = [&](double corrTime, int step) {
        PppSolverConfig cfg = kinematicConfig();
        cfg.combined = false;
        cfg.filter.codeCorrTimeS = cfg.filter.phaseCorrTimeS = corrTime;
        ObsFile obs = simulate(sats, {});
        std::vector<ObsEpoch> kept;
        for (std::size_t i = 0; i < obs.epochs.size(); i += static_cast<std::size_t>(step))
            kept.push_back(obs.epochs[i]);
        obs.epochs   = kept;
        obs.interval = step;
        const auto r = PppSolver(cfg, simOrbit(sats)).solveAll(obs, {}, {});
        return r.back().sigmaZtdM;
    };
    CHECK(finalSigma(0.0, 1) < 0.5 * finalSigma(0.0, 30));
    CHECK_THAT(finalSigma(30.0, 1) / finalSigma(30.0, 30), WithinAbs(1.0, 0.25));
}

// -----------------------------------------------------------------------------
//  Session handling
// -----------------------------------------------------------------------------

namespace {

ObsFile session(int week, double sow, int n, double dt)
{
    ObsFile o;
    o.interval = dt;
    for (int i = 0; i < n; ++i) {
        ObsEpoch e;
        e.time = {week, sow + i * dt};
        o.epochs.push_back(e);
    }
    return o;
}

struct TempDir {
    fs::path path;
    explicit TempDir(const std::string& name) : path(fs::temp_directory_path() / name)
    {
        fs::remove_all(path);
        fs::create_directories(path);
    }
    ~TempDir() { std::error_code ec; fs::remove_all(path, ec); }
    void touch(const std::string& rel, const std::string& text = "x") const
    {
        fs::create_directories((path / rel).parent_path());
        std::ofstream(path / rel, std::ios::binary) << text;
    }
};

} // namespace

TEST_CASE("mergeObsFiles: orders files and drops overlapping epochs", "[gnss][session]")
{
    const auto obs = mergeObsFiles({session(2355, 100.0, 50, 0.5), session(2355, 80.0, 50, 0.5)});
    // 80.0 .. 104.5 (50 epochs) and 105.0 .. 124.5 (40 epochs)
    REQUIRE(obs.epochs.size() == 90);
    for (std::size_t i = 1; i < obs.epochs.size(); ++i)
        REQUIRE_THAT(obs.epochs[i].time.sow - obs.epochs[i - 1].time.sow, WithinAbs(0.5, 1e-9));
    CHECK(obs.interval == 0.5);
    CHECK_THROWS_AS(mergeObsFiles({}), loki::DataException);
}

TEST_CASE("observedDays: day from the observations, also across midnight", "[gnss][session]")
{
    // GPS week 2355 starts on 2025-02-23; day 5 is 2025-02-28.
    const auto one = observedDays(session(2355, 5 * 86400.0 + 35508.5, 10, 0.5));
    REQUIRE(one.size() == 1);
    CHECK(one[0].year == 2025);
    CHECK(one[0].doy == 59);
    CHECK(one[0].gpsWeek == 2355);

    const auto two = observedDays(session(2355, 6 * 86400.0 - 5.0, 20, 0.5));
    REQUIRE(two.size() == 2);
    CHECK(two[1].doy == 60);
}

TEST_CASE("resolveProductPaths: own OBS needs no station and covers two days", "[gnss][session]")
{
    const TempDir dir("loki_test_two_days");
    for (const char* d : {"059", "060"}) {
        const std::string s = std::string("2025/") + d + "/", n = std::string("2025") + d + "0000";
        dir.touch("nav/" + s + "BRDC00IGS_R_" + n + "_01D_MN.rnx.gz");
        dir.touch("sp3/" + s + "IGS0OPSFIN_" + n + "_01D_15M_ORB.SP3.gz");
        dir.touch("clk/" + s + "IGS0OPSFIN_" + n + "_01D_30S_CLK.CLK.gz");
    }
    // The better product exists for the first day only and must not be used.
    dir.touch("sp3/2025/059/COD0MGXFIN_20250590000_01D_05M_ORB.SP3.gz");
    dir.touch("clk/2025/059/COD0MGXFIN_20250590000_01D_30S_CLK.CLK.gz");

    loki::GnssConfig cfg;
    cfg.station          = "KDB";
    cfg.obsFile          = "own.rnx";
    cfg.year             = 2025;
    cfg.doy              = 59;
    cfg.ppp.enabled      = true;
    cfg.download.dataDir = dir.path.string();
    resolveProductPaths(cfg, {ProductDate::fromYearDoy(2025, 60)});

    CHECK(cfg.obsFile == "own.rnx");
    CHECK(cfg.ppp.sp3File.find("IGS0OPSFIN_20250590000") != std::string::npos);
    REQUIRE(cfg.extraDays.size() == 1);
    CHECK(cfg.extraDays[0].sp3File.find("IGS0OPSFIN_20250600000") != std::string::npos);
    CHECK(cfg.extraDays[0].clkFile.find("IGS0OPSFIN_20250600000") != std::string::npos);
    CHECK(cfg.extraDays[0].navFile.find("20250600000") != std::string::npos);
}

TEST_CASE("RinexObsParser: plain RINEX with Windows line ends needs no CRX2RNX",
          "[gnss][session]")
{
    const TempDir dir("loki_test_plain_rinex");
    const auto label = [](std::string text, const std::string& lab) {
        text.resize(60, ' ');
        return text + lab + "\r\n";
    };
    const std::string rnx =
        label("     3.04           OBSERVATION DATA    M", "RINEX VERSION / TYPE")
        + label("G    2 C1C L1C", "SYS / # / OBS TYPES")
        + label("     0.500", "INTERVAL")
        + label("", "END OF HEADER")
        + "> 2025 02 28 09 51 48.5000000  0  1\r\n"
        + "G06  22894342.926 7 120310595.47417\r\n";
    dir.touch("own.rin", rnx);

    RinexObsParser::Config cfg;
    cfg.crx2rnxPath = "does/not/exist";
    const ObsFile obs = RinexObsParser(cfg).parseGz((dir.path / "own.rin").string());
    REQUIRE(obs.epochs.size() == 1);
    REQUIRE(obs.epochs[0].satellites.size() == 1);
    const auto& o = obs.epochs[0].satellites[0].obs;
    CHECK_THAT(o.at("L1C").value, WithinAbs(120310595.474, 1e-6));
    CHECK(o.at("L1C").lli == 1);
    CHECK(observedDays(obs).front().doy == 59);
}

TEST_CASE("ConfigLoader: obs_file accepts a wildcard and a list", "[gnss][session]")
{
    const TempDir dir("loki_test_obs_wildcard");
    dir.touch("rinex/RUN_C_1_obs.rin");
    dir.touch("rinex/RUN_C_2_obs.rin");
    dir.touch("rinex/RUN_D_1_obs.rin");
    dir.touch("rinex/RUN_C_1_nav.rin");
    const auto load = [&dir](const std::string& obsFile) {
        dir.touch("cfg.json", R"({"workspace": ")" + dir.path.generic_string()
                  + R"(", "gnss": {"task": "kinematic_ppp", "obs_file": )" + obsFile + "}}");
        return loki::GnssConfigLoader::load(dir.path / "cfg.json").gnss;
    };
    const auto wild = load(R"("rinex/RUN_C_*_obs.rin")");
    REQUIRE(wild.obsFiles.size() == 2);
    CHECK(wild.obsFile == wild.obsFiles.front());
    CHECK(wild.mode == "kinematic");
    CHECK(wild.ppp.enabled);
    CHECK(load(R"(["rinex/RUN_C_1_obs.rin", "rinex/RUN_D_1_obs.rin"])").obsFiles.size() == 2);
    CHECK(load(R"("")").obsFiles.empty());
    CHECK_THROWS_AS(load(R"("rinex/NONE_*.rin")"), loki::ConfigException);
}
