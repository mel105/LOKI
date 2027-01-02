#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <loki/core/exceptions.hpp>
#include <loki/gnss/gnssQcAnalyzer.hpp>
#include <loki/gnss/gnssUtils.hpp>
#include <loki/gnss/keplerOrbit.hpp>
#include <loki/gnss/obsQuality.hpp>
#include <loki/gnss/relativity.hpp>
#include <loki/gnss/signalBands.hpp>

#include <algorithm>
#include <cmath>
#include <functional>
#include <numbers>
#include <random>

using namespace loki::gnss;
using Catch::Matchers::WithinAbs;

namespace {

constexpr double LIGHT = 299792458.0, L1 = 1575.42e6, L2 = 1227.60e6;
constexpr double PI    = std::numbers::pi;
constexpr int    WEEK = 2305, N_SATELLITES = 24, N_EPOCHS = 361;
constexpr double START = 432000.0, INTERVAL = 30.0;
const std::array<double, 3> STATION{3979316.0, 1050312.0, 4857067.0};

/// 24 satellites in six planes.
NavFile constellation()
{
    NavFile nav;
    for (int i = 0; i < N_SATELLITES; ++i) {
        GpsBroadcastEph e;
        e.prn    = i + 1;
        e.toe    = GpsTime{WEEK, START + 3600.0};
        e.toc    = e.toe;
        e.week   = WEEK;
        e.sqrtA  = 5153.7;
        e.i0     = 55.0 * PI / 180.0;
        e.Omega0 = (i / 4) * PI / 3.0;
        e.M0     = (i % 4) * PI / 2.0 + (i / 4) * PI / 12.0;
        nav.gpsEph.push_back(e);
    }
    return nav;
}

/// What is changed in the simulated data.
struct Damage {
    /// Cycles added to the phases on both bands from an epoch on.
    std::function<std::pair<int, int>(int prn, int epoch)> slip = [](int, int) { return std::pair(0, 0); };
    std::function<bool(int prn, int epoch)> missing   = [](int, int) { return false; };
    std::function<double(int epoch)>        codeClock = [](int) { return 0.0; };      // [s]
    std::function<double(int epoch)>        phaseClock = [](int) { return 0.0; };     // [s]
    double                                  multipath{0.0};                            // amplitude on C1C [m]
};

ObsFile simulate(const NavFile& nav, const Damage& damage = {})
{
    std::mt19937                     random(1);
    std::normal_distribution<double> code(0.0, 0.3), phase(0.0, 0.002);
    ObsFile                          obs;
    obs.rinexVersion           = "3.04";
    obs.interval               = INTERVAL;
    obs.receiver.antennaType   = "TEST";
    obs.receiver.receiverType  = "TEST";
    obs.receiver.approxX       = STATION[0];
    obs.receiver.approxY       = STATION[1];
    obs.receiver.approxZ       = STATION[2];
    const double up = std::hypot(STATION[0], STATION[1], STATION[2]);
    for (int k = 0; k < N_EPOCHS; ++k) {
        ObsEpoch ep;
        ep.time = GpsTime{WEEK, START + k * INTERVAL};
        for (int prn = 1; prn <= N_SATELLITES; ++prn) {
            double                range = 0.0;
            SatState              s;
            std::array<double, 3> d{};
            for (int i = 0; i < 3; ++i) {
                s = KeplerOrbit::compute(nav, GnssSystem::GPS, prn, shiftTime(ep.time, -range / LIGHT));
                const auto p = Relativity::rotateSatPosition({s.x, s.y, s.z}, range / LIGHT);
                for (std::size_t j = 0; j < 3; ++j) d[j] = p[j] - STATION[j];
                range = std::hypot(d[0], d[1], d[2]);
            }
            const double sinE = (d[0] * STATION[0] + d[1] * STATION[1] + d[2] * STATION[2]) / range / up;
            if (sinE < std::sin(8.0 * PI / 180.0) || damage.missing(prn, k)) continue;
            const double ionosphere = 3.0 / std::max(sinE, 0.3);
            const double gamma      = (L1 / L2) * (L1 / L2);
            const double rho        = range - s.clkBias * LIGHT + 2.4 / sinE;
            const auto [n1, n2]     = damage.slip(prn, k);
            const double wave       = damage.multipath * std::sin(2.0 * PI * k * INTERVAL / 600.0);
            SatObs       o;
            o.system = GnssSystem::GPS;
            o.prn    = prn;
            const auto put = [&o](const char* name, double v) { o.obs[name] = {v, 0, 0, true}; };
            const double pc = rho + damage.codeClock(k) * LIGHT, lc = rho + damage.phaseClock(k) * LIGHT;
            put("C1C", pc + ionosphere + wave + code(random));
            put("C2W", pc + gamma * ionosphere + code(random));
            put("L1C", (lc - ionosphere + phase(random)) * L1 / LIGHT + 1000.0 + n1);
            put("L2W", (lc - gamma * ionosphere + phase(random)) * L2 / LIGHT + 2000.0 + n2);
            put("S1C", 45.0);
            put("S2W", 20.0);
            ep.satellites.push_back(o);
        }
        if (!ep.satellites.empty()) obs.epochs.push_back(ep);
    }
    return obs;
}

ObsQualityResult check(const ObsFile& obs, const NavFile* nav)
{
    return ObsQuality(loki::GnssQcConfig{}, {"GPS"}, 10.0).analyze(obs, nav);
}

/// Satellite visible during the whole simulation.
int steadySatellite(const ObsQualityResult& r)
{
    const double length = (N_EPOCHS - 1) * INTERVAL;
    for (const auto& v : r.visible)
        if (v.end.totalSeconds() - v.start.totalSeconds() == length) return std::stoi(v.satellite.substr(1));
    FAIL("no satellite is visible all the time");
    return 0;
}

const QcCheck& find(const std::vector<QcCheck>& checks, const std::string& name)
{
    const auto it = std::find_if(checks.begin(), checks.end(), [&](const QcCheck& c) { return c.name == name; });
    REQUIRE(it != checks.end());
    return *it;
}

} // namespace

TEST_CASE("ObsQuality: undamaged data are complete and without interruptions", "[gnss][qc]")
{
    const auto nav = constellation();
    const auto obs = simulate(nav);
    const auto r   = check(obs, &nav);
    REQUIRE(r.nEpochs == static_cast<std::size_t>(N_EPOCHS));
    REQUIRE(r.nExpectedEpochs == r.nEpochs);
    REQUIRE(r.intervalS == INTERVAL);
    REQUIRE(r.hasElevations);
    REQUIRE(r.headerDistanceM < 20.0);
    REQUIRE(r.interruptions.empty());
    REQUIRE(r.clockJumps.empty());
    REQUIRE(r.systems.size() == 1);
    REQUIRE(r.systems[0].neverTracked.empty());
    REQUIRE(r.systems[0].nObserved == r.systems[0].nExpected);
    REQUIRE(r.systems[0].nComplete == r.systems[0].nExpected);
    // Only the noise of the code is left, 0.3 m.
    REQUIRE(r.signals.size() == 2);
    REQUIRE_THAT(r.signals[0].overMask.multipath(), WithinAbs(0.3, 0.02));
    REQUIRE_THAT(r.signals[0].overMask.strength(), WithinAbs(45.0, 1.0e-9));

    // The encrypted code on L2 is not rated by its strength.
    const auto checks = rateObservations(obs, r, loki::GnssQcLimits{});
    REQUIRE(worstVerdict(checks) == QcVerdict::GOOD);
}

TEST_CASE("ObsQuality: cycle slips are found at the right epoch", "[gnss][qc]")
{
    const auto nav = constellation();
    const int  prn = steadySatellite(check(simulate(nav), &nav));
    constexpr int AT = 180;
    // (9, 7) is nearly invisible in the difference of the phases, (5, 4) makes 2.6 cm.
    for (const auto& [n1, n2] : {std::pair(1, 0), std::pair(0, 1), std::pair(1, 1), std::pair(5, 4), std::pair(9, 7)}) {
        INFO("slip " << n1 << " " << n2);
        Damage damage;
        damage.slip = [&, a = n1, b = n2](int p, int k) { return p == prn && k >= AT ? std::pair(a, b) : std::pair(0, 0); };
        const auto r = check(simulate(nav, damage), &nav);
        REQUIRE(r.interruptions.size() == 1);
        REQUIRE(r.interruptions[0].kind == InterruptionKind::SLIP);
        REQUIRE(r.interruptions[0].satellite == satelliteName(GnssSystem::GPS, prn));
        REQUIRE_THAT(r.interruptions[0].time.sow, WithinAbs(START + AT * INTERVAL, INTERVAL));
    }
}

TEST_CASE("ObsQuality: a slip at the start of an arc does not mark the whole arc", "[gnss][qc]")
{
    // A slip at the second epoch of the arc must not spoil the epochs after it.
    const auto nav = constellation();
    const int  prn = steadySatellite(check(simulate(nav), &nav));
    Damage     damage;
    damage.slip = [prn](int p, int k) { return p == prn && k >= 1 ? std::pair(0, 1) : std::pair(0, 0); };
    REQUIRE(check(simulate(nav, damage), &nav).interruptions.size() <= 2);
}

TEST_CASE("ObsQuality: gaps of the file and of one satellite", "[gnss][qc]")
{
    const auto nav = constellation();
    const int  prn = steadySatellite(check(simulate(nav), &nav));
    Damage     damage;
    damage.missing = [prn](int p, int k) { return (k >= 100 && k < 110) || (p == prn && k >= 200 && k < 204); };
    const auto r = check(simulate(nav, damage), &nav);
    REQUIRE(r.nExpectedEpochs - r.nEpochs == 10);
    REQUIRE(r.gaps.size() == 1);
    REQUIRE(r.gaps[0].missingEpochs == 10);
    REQUIRE(r.interruptions.size() == 1);
    REQUIRE(r.interruptions[0].kind == InterruptionKind::GAP);
    REQUIRE_THAT(r.interruptions[0].durationS, WithinAbs(5 * INTERVAL, 1.0e-6));
    REQUIRE(r.systems[0].nExpected - r.systems[0].nObserved == 4);
}

TEST_CASE("ObsQuality: a satellite that was never recorded is named", "[gnss][qc]")
{
    const auto nav = constellation();
    const int  prn = steadySatellite(check(simulate(nav), &nav));
    Damage     damage;
    damage.missing = [prn](int p, int) { return p == prn; };
    const auto obs = simulate(nav, damage);
    const auto r   = check(obs, &nav);
    REQUIRE(r.systems[0].neverTracked == std::vector<std::string>{satelliteName(GnssSystem::GPS, prn)});
    REQUIRE(find(rateObservations(obs, r, {}), "Satellites GPS").verdict == QcVerdict::WARNING);
}

TEST_CASE("ObsQuality: jumps of the receiver clock", "[gnss][qc]")
{
    const auto   nav  = constellation();
    const auto   step = [](int k) { return 2.0e-5 + k * 1.0e-7 + (k >= 150 ? 1.0e-3 : 0.0); };
    const auto   drift = [](int k) { return 2.0e-5 + k * 1.0e-7; };
    const double at   = START + 150 * INTERVAL;
    Damage       damage;
    damage.codeClock  = step;
    damage.phaseClock = step;

    SECTION("in the codes and phases") {
        const auto obs = simulate(nav, damage);
        const auto r   = check(obs, &nav);
        REQUIRE(r.clockJumps.size() == 1);
        REQUIRE_FALSE(r.clockJumps[0].codeOnly);
        REQUIRE_THAT(r.clockJumps[0].milliseconds, WithinAbs(1.0, 0.001));
        REQUIRE_THAT(r.clockJumps[0].time.sow, WithinAbs(at, 1.0e-6));
        REQUIRE(r.interruptions.empty());
        REQUIRE(find(rateObservations(obs, r, {}), "Receiver clock").verdict == QcVerdict::GOOD);
    }
    SECTION("only in the codes") {
        damage.phaseClock = drift;
        const auto obs = simulate(nav, damage);
        const auto r   = check(obs, &nav);
        REQUIRE(r.clockJumps.size() == 1);
        REQUIRE(r.clockJumps[0].codeOnly);
        REQUIRE_THAT(r.clockJumps[0].milliseconds, WithinAbs(1.0, 0.001));
        REQUIRE(r.interruptions.empty());
        REQUIRE(find(rateObservations(obs, r, {}), "Receiver clock").verdict == QcVerdict::WARNING);
        REQUIRE_THAT(r.signals[0].overMask.multipath(), WithinAbs(0.3, 0.02));
    }
}

TEST_CASE("ObsQuality: multipath is measured on the signal that has it", "[gnss][qc]")
{
    const auto nav = constellation();
    Damage     damage;
    damage.multipath = 2.0;
    const auto obs = simulate(nav, damage);
    const auto r   = check(obs, &nav);
    REQUIRE_THAT(r.signals[0].overMask.multipath(), WithinAbs(std::hypot(2.0 / std::sqrt(2.0), 0.3), 0.05));
    REQUIRE_THAT(r.signals[1].overMask.multipath(), WithinAbs(0.3, 0.02));
    REQUIRE(find(rateObservations(obs, r, {}), "Multipath").verdict == QcVerdict::BAD);
}

TEST_CASE("ObsQuality: works without the NAV file", "[gnss][qc]")
{
    const auto nav = constellation();
    const auto clean = check(simulate(nav), nullptr);
    REQUIRE_FALSE(clean.hasElevations);
    REQUIRE(clean.interruptions.empty());
    REQUIRE(clean.visible.empty());
    REQUIRE(clean.systems[0].nExpected == 0);
    REQUIRE(clean.systems[0].nObserved > 0);
}

TEST_CASE("ObsQuality: epochs out of order and too few epochs", "[gnss][qc]")
{
    const auto nav = constellation();
    auto       obs = simulate(nav);
    std::swap(obs.epochs[10], obs.epochs[11]);
    obs.epochs.insert(obs.epochs.begin() + 20, obs.epochs[20]);
    const auto r = check(obs, &nav);
    REQUIRE(r.nDisorderedEpochs == 2);
    REQUIRE(r.nEpochs == static_cast<std::size_t>(N_EPOCHS));
    REQUIRE(r.interruptions.empty());
    obs.epochs.resize(1);
    REQUIRE_THROWS_AS(check(obs, &nav), loki::DataException);
}
