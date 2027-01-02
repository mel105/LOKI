#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <loki/core/exceptions.hpp>
#include <loki/gnss/broadcastQuality.hpp>
#include <loki/gnss/clkParser.hpp>
#include <loki/gnss/clockQuality.hpp>
#include <loki/gnss/gnssQcAnalyzer.hpp>
#include <loki/gnss/gnssUtils.hpp>
#include <loki/gnss/keplerOrbit.hpp>
#include <loki/gnss/orbitQuality.hpp>
#include <loki/gnss/rinexNavParser.hpp>
#include <loki/gnss/seriesCheck.hpp>
#include <loki/gnss/signalBands.hpp>
#include <loki/gnss/sp3Parser.hpp>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <string>
#include <vector>

using namespace loki::gnss;
using loki::GnssQcLimits;
using Catch::Matchers::WithinAbs;

// The sample files of 16 invented GLONASS satellites are made by tools/samples/make_samples.py,
// which computes the orbits on its own: the two computations check each other.

namespace {

const std::string SAMPLES = LOKI_SAMPLES_INPUT;
const std::vector<std::string> GLONASS{"GLONASS"};
constexpr double DAY0 = 432000.0;       // 2024-03-01, GPS seconds of the week

template <typename List>
const auto& of(const List& satellites, const std::string& name)
{
    const auto it = std::find_if(satellites.begin(), satellites.end(), [&](const auto& s) { return s.satellite == name; });
    REQUIRE(it != satellites.end());
    return *it;
}

QcVerdict verdictOf(const std::vector<QcCheck>& checks, const std::string& name)
{
    const auto it = std::find_if(checks.begin(), checks.end(), [&](const QcCheck& c) { return c.name == name; });
    REQUIRE(it != checks.end());
    return it->verdict;
}

/// Clocks of 8 GPS satellites every 30 s with a linear error and a small wave.
SatelliteClocks quietClocks(int epochs = 400)
{
    SatelliteClocks out;
    for (int s = 1; s <= 8; ++s)
        for (int k = 0; k < epochs; ++k)
            out[satelliteName(GnssSystem::GPS, s)].emplace_back(
                30.0 * k, 1.0e-5 * s + 1.0e-12 * s * 30.0 * k + 1.0e-11 * std::sin(0.05 * k + s));
    return out;
}

} // namespace

// -- Series ----------------------------------------------------------------------------------------

TEST_CASE("findWrongValues names the wrong values with their size", "[gnss][qc]")
{
    std::vector<double>          times;
    std::vector<Eigen::Vector3d> values;
    for (int i = 0; i < 40; ++i) {
        const double t = 0.1 * i;
        times.push_back(t);
        values.emplace_back(std::sin(t), std::cos(t), t);
    }
    WrongValueSearch search;
    search.limit = 0.01;
    REQUIRE(findWrongValues(times, values, search).empty());

    values[0].x() += 0.5;
    values[20].z() -= 0.3;
    values[21].y() += 0.4;
    auto wrong = findWrongValues(times, values, search);
    std::sort(wrong.begin(), wrong.end(), [](const WrongValue& a, const WrongValue& b) { return a.index < b.index; });
    REQUIRE(wrong.size() == 3);
    REQUIRE(wrong[0].index == 0);
    REQUIRE_THAT(wrong[0].error.x(), WithinAbs(0.5, 0.01));
    REQUIRE(wrong[1].index == 20);
    REQUIRE_THAT(wrong[1].error.z(), WithinAbs(-0.3, 0.01));
    REQUIRE(wrong[2].index == 21);
    REQUIRE_THAT(wrong[2].error.y(), WithinAbs(0.4, 0.01));
}

TEST_CASE("commonInterval and medianOf", "[gnss][qc]")
{
    REQUIRE(commonInterval({0.0, 30.0, 60.0, 180.0, 210.0}) == 30.0);
    REQUIRE(commonInterval({5.0}) == 0.0);
    REQUIRE(medianOf({3.0, 1.0, 10.0}) == 3.0);
    REQUIRE(medianOf({1.0, 2.0}) == 1.5);
    REQUIRE(std::isnan(medianOf({})));
}

// -- Orbits ----------------------------------------------------------------------------------------

TEST_CASE("OrbitQuality finds the faults in the sample SP3 file", "[gnss][qc]")
{
    const Sp3File sp3 = Sp3Parser{}.parse(SAMPLES + "gnss_demo.sp3");
    REQUIRE(sp3.coordinateSystem == "IGS20");
    REQUIRE(sp3.orbitType == "FIT");
    REQUIRE(sp3.agency == "LOKI");

    const OrbitQualityResult r = OrbitQuality(0.1, GLONASS).analyze(sp3);
    REQUIRE(r.intervalS == 900.0);
    REQUIRE(r.epochs.size() == 49);
    REQUIRE(r.nExpectedEpochs == 49);
    REQUIRE(r.gaps.empty());
    REQUIRE(r.satellites.size() == 16);
    for (const SatelliteOrbitQuality& s : r.satellites) {
        INFO(s.satellite);
        // The forces left out in the generator move the satellite by about a metre.
        REQUIRE(s.rmsM() < 1.5);
        REQUIRE(s.wrong.size() == (s.satellite == "R05" ? 1u : 0u));
        REQUIRE(s.gaps.size() == (s.satellite == "R09" ? 1u : 0u));
    }
    const WrongPosition& wrong = of(r.satellites, "R05").wrong.front();
    REQUIRE(wrong.time.sow == DAY0 + 4 * 3600.0);
    REQUIRE_THAT(wrong.errorM, WithinAbs(0.5, 0.03));
    const ProductGap& gap = of(r.satellites, "R09").gaps.front();
    REQUIRE(gap.start.sow == DAY0 + 5.75 * 3600.0);
    REQUIRE(gap.end.sow == DAY0 + 7.5 * 3600.0);
    REQUIRE(gap.missingEpochs == 6);

    const auto checks = rateOrbits(r, GnssQcLimits{});
    REQUIRE(verdictOf(checks, "Epochs") == QcVerdict::GOOD);
    REQUIRE(verdictOf(checks, "Positions") == QcVerdict::WARNING);
    REQUIRE(verdictOf(checks, "Single positions") == QcVerdict::WARNING);
    REQUIRE(verdictOf(checks, "Computed orbit") == QcVerdict::GOOD);
}

TEST_CASE("OrbitQuality finds missing epochs and a satellite that left its orbit", "[gnss][qc]")
{
    Sp3File sp3 = Sp3Parser{}.parse(SAMPLES + "gnss_demo.sp3");
    for (std::size_t i = 25; i < sp3.epochs.size(); ++i)
        for (Sp3SatState& s : sp3.epochs[i].satellites)
            if (s.prn == 1) s.x += 0.002 * static_cast<double>(i - 24);     // 2 m more in every epoch
    sp3.epochs.erase(sp3.epochs.begin() + 10, sp3.epochs.begin() + 13);

    const OrbitQualityResult r = OrbitQuality(0.1, GLONASS).analyze(sp3);
    REQUIRE(r.nExpectedEpochs == 49);
    REQUIRE(r.gaps.size() == 1);
    REQUIRE(r.gaps.front().missingEpochs == 3);
    REQUIRE(of(r.satellites, "R02").gaps.empty());
    REQUIRE(of(r.satellites, "R01").rmsM() > 5.0);
    REQUIRE(of(r.satellites, "R02").rmsM() < 1.5);
    const auto checks = rateOrbits(r, GnssQcLimits{});
    REQUIRE(verdictOf(checks, "Epochs") == QcVerdict::WARNING);
    REQUIRE(verdictOf(checks, "Computed orbit") == QcVerdict::WARNING);

    sp3.epochs.resize(1);
    REQUIRE_THROWS_AS(OrbitQuality(0.1, GLONASS).analyze(sp3), loki::DataException);
}

// -- Clocks ----------------------------------------------------------------------------------------

TEST_CASE("ClockQuality separates jumps, single wrong values and jumps of the reference", "[gnss][qc]")
{
    SatelliteClocks clocks = quietClocks();
    for (std::size_t k = 100; k < 400; ++k) clocks["G03"][k].second += 5.0e-9;
    clocks["G05"][200].second -= 3.0e-9;
    for (auto& [name, series] : clocks)
        for (std::size_t k = 300; k < 400; ++k) series[k].second += 1.0e-7;
    auto& gap = clocks["G07"];
    gap.erase(gap.begin() + 50, gap.begin() + 60);

    const ClockQualityResult r = ClockQuality(1.0, {"GPS"}).analyze(clocks);
    REQUIRE(r.intervalS == 30.0);
    REQUIRE(r.nEpochs == 400);
    REQUIRE(r.gaps.empty());
    REQUIRE(r.commonSteps.size() == 1);
    REQUIRE(r.commonSteps.front().time.totalSeconds() == 9000.0);
    REQUIRE_THAT(r.commonSteps.front().nanoseconds, WithinAbs(100.0, 0.1));
    for (const SatelliteClockQuality& s : r.satellites) {
        INFO(s.satellite);
        REQUIRE(s.steps.size() == (s.satellite == "G03" || s.satellite == "G05" ? 1u : 0u));
        REQUIRE(s.noiseNs < 0.05);
    }
    const ClockStep& jump = of(r.satellites, "G03").steps.front();
    REQUIRE(jump.time.totalSeconds() == 3000.0);
    REQUIRE_THAT(jump.nanoseconds, WithinAbs(5.0, 0.1));
    REQUIRE_FALSE(jump.single);
    const ClockStep& single = of(r.satellites, "G05").steps.front();
    REQUIRE(single.time.totalSeconds() == 6000.0);
    REQUIRE_THAT(single.nanoseconds, WithinAbs(-3.0, 0.1));
    REQUIRE(single.single);
    REQUIRE(of(r.satellites, "G07").gaps.size() == 1);
    REQUIRE(of(r.satellites, "G07").gaps.front().missingEpochs == 10);
    REQUIRE(verdictOf(rateClocks(r, nullptr, GnssQcLimits{}), "Jumps") == QcVerdict::WARNING);
}

TEST_CASE("compareClocks ignores the reference clock and names the worst satellite", "[gnss][qc]")
{
    const SatelliteClocks a = quietClocks(50);
    SatelliteClocks       b = a;
    for (auto& [name, series] : b)
        for (auto& [t, v] : series) v += 1.0e-6 + 1.0e-9 * t;
    ClockAgreement same = compareClocks(a, b);
    REQUIRE(same.nCompared == 400);
    REQUIRE_THAT(same.rmsNs, WithinAbs(0.0, 1e-4));

    for (auto& [t, v] : b["G04"]) v += 2.0e-9;
    same = compareClocks(a, b);
    REQUIRE_THAT(same.rmsNs, WithinAbs(0.0, 1e-4));         // one satellite does not make it another product
    REQUIRE(same.worstSatellite == "G04");
    REQUIRE_THAT(same.worstNs, WithinAbs(2.0, 1e-3));
}

TEST_CASE("The sample CLK file has one jump and one gap", "[gnss][qc]")
{
    const SatelliteClocks    clk = clocksOf(ClkParser{}.parse(SAMPLES + "gnss_demo.clk"));
    const ClockQualityResult r   = ClockQuality(1.0, GLONASS).analyze(clk);
    for (const SatelliteClockQuality& s : r.satellites) {
        INFO(s.satellite);
        REQUIRE(s.steps.size() == (s.satellite == "R12" ? 1u : 0u));
        REQUIRE(s.gaps.size() == (s.satellite == "R03" ? 1u : 0u));
    }
    REQUIRE_THAT(of(r.satellites, "R12").steps.front().nanoseconds, WithinAbs(8.0, 0.1));
}

// -- Broadcast messages ----------------------------------------------------------------------------

TEST_CASE("compareBroadcast finds the wrong message of the sample NAV file", "[gnss][qc]")
{
    const Sp3File sp3 = Sp3Parser{}.parse(SAMPLES + "gnss_demo.sp3");
    const NavFile nav = RinexNavParser{}.parse(SAMPLES + "gnss_demo_glonass.rnx");
    const auto    r   = compareBroadcast(nav, sp3, clocksOf(sp3), nullptr, GLONASS);
    REQUIRE_FALSE(r.antennas);
    for (const SatelliteBroadcastQuality& s : r.satellites) {
        INFO(s.satellite);
        REQUIRE(s.nWithoutMessage == 0);
        if (s.satellite == "R14") REQUIRE(s.worstRangeM > 20.0);
        else REQUIRE(s.rangeRmsM < 1.5);
    }
    const auto checks = rateBroadcast(r, GnssQcLimits{});
    REQUIRE(verdictOf(checks, "Messages") == QcVerdict::GOOD);
    REQUIRE(verdictOf(checks, "Against SP3 GLONASS") == QcVerdict::WARNING);
}

TEST_CASE("compareBroadcast knows what the clocks of GPS and BeiDou belong to", "[gnss][qc]")
{
    constexpr double LIGHT = 299792458.0, GM = 3.986004418e14;
    const double     f1 = bandFrequency(GnssSystem::BEIDOU, '2'), f3 = bandFrequency(GnssSystem::BEIDOU, '6');
    const double     alpha = f1 * f1 / (f1 * f1 - f3 * f3);
    NavFile          nav;
    for (int i = 0; i < 5; ++i) {
        const double delay = 1.0e-8 * (i - 2), af0 = 1.0e-5 * i, m0 = 1.2 * i;
        const auto   fill  = [&](auto& e) {
            e.prn   = 21 + i;
            e.toe   = GpsTime{2303, DAY0 + 3600.0};
            e.toc   = e.toe;
            e.week  = 2303;
            e.e     = 0.01;
            e.i0    = 0.96;
            e.M0    = m0;
            e.Omega0 = 0.5 * i;
            e.af0   = af0;
        };
        GpsBroadcastEph g;
        fill(g);
        g.sqrtA = 5153.7;
        g.TGD   = delay;
        nav.gpsEph.push_back(g);
        BdsBroadcastEph c;
        fill(c);
        c.sqrtA = 5282.6;
        c.TGD1  = delay;
        nav.bdsEph.push_back(c);
    }
    Sp3File         sp3;
    SatelliteClocks clocks;
    for (int k = 0; k < 9; ++k) {
        Sp3Epoch epoch;
        epoch.time = GpsTime{2303, DAY0 + 900.0 * k};
        for (const GnssSystem system : {GnssSystem::GPS, GnssSystem::BEIDOU}) {
            for (int i = 0; i < 5; ++i) {
                const SatState b = KeplerOrbit::compute(nav, system, 21 + i, epoch.time);
                REQUIRE(b.valid);
                Sp3SatState    s;
                s.system = system;
                s.prn    = 21 + i;
                // The third satellite is really 3 m higher than in its message.
                const double lift = i == 2 ? 1.0 + 3.0 / std::hypot(b.x, b.y, b.z) : 1.0;
                s.x = lift * b.x / 1000.0;
                s.y = lift * b.y / 1000.0;
                s.z = lift * b.z / 1000.0;
                epoch.satellites.push_back(s);
                // Clock for two frequencies: of GPS directly in the message, of BeiDou it is for B3I.
                const double af0 = 1.0e-5 * i, delay = 1.0e-8 * (i - 2);
                clocks[satelliteName(system, 21 + i)].emplace_back(
                    epoch.time.totalSeconds(), system == GnssSystem::GPS ? af0 : af0 - alpha * delay);
            }
        }
        sp3.epochs.push_back(std::move(epoch));
    }
    const auto r = compareBroadcast(nav, sp3, clocks, nullptr, {"GPS", "BEIDOU"});
    REQUIRE(r.satellites.size() == 10);
    for (const SatelliteBroadcastQuality& s : r.satellites) {
        INFO(s.satellite);
        const bool   lifted = s.satellite.substr(1) == "23";
        const double radius = std::pow(s.system == GnssSystem::GPS ? 5153.7 : 5282.6, 2);
        REQUIRE(s.nUnhealthy == 0);
        REQUIRE(s.errors.size() == 9);
        for (const BroadcastError& e : s.errors) {
            REQUIRE_THAT(e.orbit.x(), WithinAbs(lifted ? -3.0 : 0.0, 1e-5));
            REQUIRE_THAT(e.orbit.tail<2>().norm(), WithinAbs(0.0, 1e-5));
        }
        // The relativistic effect is 2 r v / c, 6 m here; the rest comes from its different forms.
        REQUIRE(2.0 * 0.01 * std::sqrt(GM * radius) / LIGHT > 6.0);
        REQUIRE(s.clockRmsM < 0.01);
    }
}
