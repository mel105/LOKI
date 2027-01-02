/**
 * @file gnssQcProducts.cpp
 * @brief Verdicts, protocol and CSV files of orbits, clocks and broadcast messages.
 */
#include <loki/gnss/gnssQcAnalyzer.hpp>

#include "qcFormat.hpp"
#include "qcRating.hpp"

#include <loki/gnss/signalBands.hpp>
#include <loki/io/csvTable.hpp>

#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>
#include <map>
#include <numbers>

using namespace loki;

namespace loki::gnss {

using qcrating::atLeast;
using qcrating::atMost;
using qcrating::join;
using qcrating::limitText;
using qcreport::fixed;
using qcreport::mjdGps;
using qcreport::numbers;
using qcreport::texts;
using qcreport::timeText;

namespace {

constexpr std::size_t MAX_ROWS  = 300;      // of a list in the protocol; the CSV files have all rows
constexpr double      NONE      = std::numeric_limits<double>::quiet_NaN();
constexpr double      STEP_S    = 900.0;    // of smooth curves in the CSV files

using Verdict = std::function<QcVerdict(double, const GnssQcLimit&)>;

double percentOf(std::size_t part, std::size_t whole)
{
    return whole == 0 ? NONE : 100.0 * static_cast<double>(part) / static_cast<double>(whole);
}

std::string range(double low, double high, int decimals)
{
    const std::string a = fixed(low, decimals), b = fixed(high, decimals);
    return a == b ? a : a + " to " + b;
}

/**
 * One value of every satellite against a limit. A few bad satellites can be left out, so only
 * many of them make the whole product bad.
 */
QcCheck rateSatellites(const std::string& name, const std::vector<std::pair<std::string, double>>& values,
                       const GnssQcLimit& limit, double satellitesPercent, const Verdict& verdictOf,
                       const std::string& unit, int decimals)
{
    QcCheck                  out{name, QcVerdict::GOOD, "no data"};
    std::vector<std::string> named;
    std::size_t              bad = 0;
    double                   low = std::numeric_limits<double>::infinity(), high = -low;
    for (const auto& [satellite, x] : values) {
        if (!std::isfinite(x)) continue;
        low  = std::min(low, x);
        high = std::max(high, x);
        const QcVerdict v = verdictOf(x, limit);
        if (v != QcVerdict::GOOD) named.push_back(satellite + " " + fixed(x, decimals));
        if (v == QcVerdict::BAD) ++bad;
    }
    if (high < low) return out;
    out.reason = range(low, high, decimals) + unit;
    if (named.empty()) return out;
    out.verdict = percentOf(bad, values.size()) > satellitesPercent ? QcVerdict::BAD : QcVerdict::WARNING;
    out.reason += "; over the limit " + fixed(limit.warning, decimals) + ": " + join(named);
    return out;
}

/// Recorded epochs of a file.
QcCheck rateEpochs(std::size_t recorded, std::size_t expected, double intervalS, const GnssQcLimits& limits)
{
    const double    percent = percentOf(recorded, expected);
    const QcVerdict v       = atLeast(percent, limits.productsPercent);
    return {"Epochs", v, std::to_string(recorded) + " every " + fixed(intervalS, 0) + " s, " + fixed(percent, 2)
                             + " % of the time" + limitText(v, limits.productsPercent, 1, " %")};
}

/// Missing epochs in all gaps.
std::size_t missingOf(const std::vector<ProductGap>& gaps)
{
    std::size_t n = 0;
    for (const ProductGap& g : gaps) n += g.missingEpochs;
    return n;
}

void reportGaps(qcreport::TextReport& p, const std::vector<std::pair<std::string, ProductGap>>& gaps)
{
    for (std::size_t i = 0; i < std::min(MAX_ROWS, gaps.size()); ++i)
        p.line(gaps[i].first + "   " + timeText(gaps[i].second.start) + "  to  " + timeText(gaps[i].second.end) + "   "
               + std::to_string(gaps[i].second.missingEpochs) + " epochs");
}

template <typename Satellites>
std::vector<std::pair<std::string, ProductGap>> allGaps(const Satellites& satellites, const std::vector<ProductGap>& ofFile)
{
    std::vector<std::pair<std::string, ProductGap>> out;
    for (const ProductGap& g : ofFile) out.emplace_back("all", g);
    for (const auto& s : satellites)
        for (const ProductGap& g : s.gaps) out.emplace_back(s.satellite, g);
    return out;
}

/// Every satellite with every item of its list, for long tables.
template <typename Satellites, typename List>
auto unfold(const Satellites& satellites, const List& list)
{
    std::vector<std::pair<std::string, typename std::decay_t<decltype(list(satellites.front()))>::value_type>> out;
    for (const auto& s : satellites)
        for (const auto& x : list(s)) out.emplace_back(s.satellite, x);
    return out;
}

} // namespace

// =============================================================================
//  Verdicts
// =============================================================================

std::vector<QcCheck> rateOrbits(const OrbitQualityResult& r, const GnssQcLimits& limits)
{
    std::vector<QcCheck> out{rateEpochs(r.epochs.size(), r.nExpectedEpochs, r.intervalS, limits)};
    if (r.nDisorderedEpochs > 0)
        out.push_back({"Order of epochs", QcVerdict::WARNING,
                       std::to_string(r.nDisorderedEpochs) + " epochs are repeated or older than the previous one"});
    std::vector<std::pair<std::string, double>> complete, wrong, distance;
    std::vector<std::string>                    failed, predicted, maneuvers;
    for (const SatelliteOrbitQuality& s : r.satellites) {
        complete.emplace_back(s.satellite, percentOf(s.nPositions, r.epochs.size()));
        double worst = 0.0;
        for (const WrongPosition& w : s.wrong) worst = std::max(worst, w.errorM);
        wrong.emplace_back(s.satellite, worst);
        distance.emplace_back(s.satellite, s.rmsM());
        if (s.points.empty() && s.nPositions > 0) failed.push_back(s.satellite);
        if (s.nPredicted > 0) predicted.push_back(s.satellite);
        if (s.nManeuvers > 0) maneuvers.push_back(s.satellite);
    }
    out.push_back(rateSatellites("Positions", complete, limits.productsPercent, limits.satellitesPercent, atLeast, " %", 1));
    QcCheck single = rateSatellites("Single positions", wrong, limits.positionErrorM, limits.satellitesPercent, atMost, " m", 2);
    if (single.verdict == QcVerdict::GOOD) single.reason = "all fit their neighbours";
    out.push_back(std::move(single));
    QcCheck fit = rateSatellites("Computed orbit", distance, limits.orbitFitM, limits.satellitesPercent, atMost, " m from it", 2);
    if (fit.verdict != QcVerdict::GOOD) fit.reason += "; a manoeuvre or wrong positions";
    if (!failed.empty()) {
        fit.verdict = std::max(fit.verdict, QcVerdict::WARNING);
        fit.reason += "; no orbit for " + join(failed);
    }
    out.push_back(std::move(fit));
    if (!predicted.empty())
        out.push_back({"Predicted positions", QcVerdict::WARNING,
                       std::to_string(predicted.size()) + " satellites have predicted positions, these are less accurate"});
    if (!maneuvers.empty())
        out.push_back({"Manoeuvres", QcVerdict::WARNING, "marked in the file: " + join(maneuvers)});
    return out;
}

std::vector<QcCheck> rateClocks(const ClockQualityResult& r, const ClockAgreement* agreement, const GnssQcLimits& limits)
{
    std::vector<QcCheck> out{rateEpochs(r.nEpochs, r.nExpectedEpochs, r.intervalS, limits)};
    std::vector<std::pair<std::string, double>> complete, jumps;
    for (const SatelliteClockQuality& s : r.satellites) {
        complete.emplace_back(s.satellite, percentOf(s.nValues, r.nEpochs));
        double worst = 0.0;
        for (const ClockStep& c : s.steps) worst = std::max(worst, std::abs(c.nanoseconds));
        jumps.emplace_back(s.satellite, worst);
    }
    out.push_back(rateSatellites("Values", complete, limits.productsPercent, limits.satellitesPercent, atLeast, " %", 1));
    QcCheck jump = rateSatellites("Jumps", jumps, limits.clockJumpNs, limits.satellitesPercent, atMost, " ns", 1);
    if (jump.verdict == QcVerdict::GOOD) jump.reason = "none over " + fixed(limits.clockJumpNs.warning, 1) + " ns";
    out.push_back(std::move(jump));
    if (!r.commonSteps.empty())
        out.push_back({"Reference clock", QcVerdict::GOOD,
                       std::to_string(r.commonSteps.size()) + (r.commonSteps.size() == 1 ? " jump" : " jumps")
                           + " of all clocks together, without an effect on positions"});
    if (agreement != nullptr) {
        const QcVerdict v = atMost(agreement->rmsNs, limits.clockDifferenceNs);
        out.push_back({"Agreement with SP3", v, fixed(agreement->rmsNs, 3) + " ns"
                           + limitText(v, limits.clockDifferenceNs, 2, " ns")
                           + (v == QcVerdict::GOOD ? "" : "; the files are probably from different centres")
                           + ", the worst " + agreement->worstSatellite + " " + fixed(agreement->worstNs, 3) + " ns"});
    }
    return out;
}

std::vector<QcCheck> rateBroadcast(const BroadcastQualityResult& r, const GnssQcLimits& limits)
{
    std::vector<QcCheck>     out;
    std::vector<std::string> missing, unhealthy;
    std::map<GnssSystem, std::vector<std::pair<std::string, double>>> systems;
    for (const SatelliteBroadcastQuality& s : r.satellites) {
        if (s.nWithoutMessage == s.nEpochs) missing.push_back(s.satellite);
        else if (s.nWithoutMessage > 0)
            missing.push_back(s.satellite + " " + fixed(percentOf(s.nWithoutMessage, s.nEpochs), 0) + " %");
        if (s.nUnhealthy > 0) unhealthy.push_back(s.satellite);
        systems[s.system].emplace_back(s.satellite, s.rangeRmsM);
    }
    out.push_back({"Messages", missing.empty() ? QcVerdict::GOOD : QcVerdict::WARNING,
                   missing.empty() ? "for all satellites and the whole time" : "missing for " + join(missing)});
    // This is a state of the satellite, not a fault of the file.
    if (!unhealthy.empty()) out.push_back({"Unhealthy satellites", QcVerdict::GOOD, join(unhealthy) + ", not compared"});
    for (const auto& [system, values] : systems)
        out.push_back(rateSatellites("Against SP3 " + systemConfigName(system), values, limits.broadcastRangeM,
                                     limits.satellitesPercent, atMost, " m in the distance", 2));
    return out;
}

// =============================================================================
//  Protocol
// =============================================================================

void GnssQcAnalyzer::_reportOrbits(qcreport::TextReport& p, const Sp3File& sp3, const OrbitQualityResult& r) const
{
    p.section("ORBITS");
    p.fact("Agency", sp3.agency.empty() ? "missing" : sp3.agency);
    p.fact("Coordinate system", sp3.coordinateSystem.empty() ? "missing" : sp3.coordinateSystem);
    p.fact("First epoch", timeText(r.epochs.front()) + " GPS time");
    p.fact("Last epoch", timeText(r.epochs.back()) + " GPS time");
    p.line("");
    p.line("Every satellite is compared with an orbit computed for every day: gravity field, Sun, Moon, sunlight.");
    p.line("Good positions are within about 1 m of it, because the computed orbit is simpler than the one in the file.");
    p.line("");
    const std::vector<int> w{10, 10, 9, 8, 10, 10, 10, 10, 0};
    p.row(w, {"satellite", "positions", "missing", "wrong", "up[m]", "along[m]", "across[m]", "space[m]", "sunlight[m2/kg]"});
    for (const SatelliteOrbitQuality& s : r.satellites) {
        const bool ok = !s.points.empty();
        p.row(w, {s.satellite, std::to_string(s.nPositions), std::to_string(missingOf(s.gaps)), std::to_string(s.wrong.size()),
                  ok ? fixed(s.rms[0], 3) : "-", ok ? fixed(s.rms[1], 3) : "-", ok ? fixed(s.rms[2], 3) : "-",
                  fixed(s.rmsM(), 3), ok ? fixed(s.sunlight, 4) : s.failure});
    }

    const auto wrong = unfold(r.satellites, [](const auto& s) -> const auto& { return s.wrong; });
    p.section("SINGLE WRONG POSITIONS: " + std::to_string(wrong.size()));
    for (std::size_t i = 0; i < std::min(MAX_ROWS, wrong.size()); ++i)
        p.line(wrong[i].first + "   " + timeText(wrong[i].second.time) + "   " + fixed(wrong[i].second.errorM, 3) + " m");
    const auto gaps = allGaps(r.satellites, r.gaps);
    p.section("MISSING POSITIONS OF SATELLITES: " + std::to_string(gaps.size()) + " gaps");
    reportGaps(p, gaps);
}

void GnssQcAnalyzer::_reportClocks(qcreport::TextReport& p, const ClockQualityResult& r) const
{
    p.section("CLOCKS OF SATELLITES");
    p.line("Changes common to all satellites are removed. Noise = what the two previous epochs do not predict.");
    p.line("");
    const std::vector<int> w{10, 10, 9, 8, 14, 16, 0};
    p.row(w, {"satellite", "values", "missing", "jumps", "offset[us]", "drift[ns/day]", "noise[ns]"});
    for (const SatelliteClockQuality& s : r.satellites)
        p.row(w, {s.satellite, std::to_string(s.nValues), std::to_string(missingOf(s.gaps)), std::to_string(s.steps.size()),
                  fixed(s.offsetUs, 3), fixed(s.driftNsPerDay, 1), fixed(s.noiseNs, 4)});
    const auto steps = unfold(r.satellites, [](const auto& s) -> const auto& { return s.steps; });
    p.section("JUMPS OF CLOCKS: " + std::to_string(steps.size()) + ", of all clocks together: "
              + std::to_string(r.commonSteps.size()));
    for (std::size_t i = 0; i < std::min(MAX_ROWS, r.commonSteps.size()); ++i)
        p.line("all   " + timeText(r.commonSteps[i].time) + "   " + fixed(r.commonSteps[i].nanoseconds, 2) + " ns");
    for (std::size_t i = 0; i < std::min(MAX_ROWS, steps.size()); ++i)
        p.line(steps[i].first + "   " + timeText(steps[i].second.time) + "   " + fixed(steps[i].second.nanoseconds, 2)
               + " ns" + (steps[i].second.single ? ", one wrong value" : ""));
    const auto gaps = allGaps(r.satellites, r.gaps);
    p.section("MISSING CLOCKS OF SATELLITES: " + std::to_string(gaps.size()) + " gaps");
    reportGaps(p, gaps);
}

void GnssQcAnalyzer::_reportBroadcast(qcreport::TextReport& p, const BroadcastQualityResult& r) const
{
    p.section("BROADCAST MESSAGES AGAINST THE PRECISE ORBITS AND CLOCKS, RMS");
    p.line(r.antennas
        ? "The messages give the antenna, SP3 the centre of mass: the offsets of antennas are corrected by ANTEX."
        : "No ANTEX file (gnss.ppp.antex_file): the height contains the distance of the antenna from the centre, 1 - 3 m.");
    p.line("The part of the clocks common to a constellation is removed (BeiDou-2 and -3 apart), delays of GLONASS codes stay.");
    p.line("Distance = mean effect of all errors on a distance measured on the Earth.");
    p.line("");
    const std::vector<int> w{10, 9, 12, 11, 9, 10, 10, 10, 13, 0};
    p.row(w, {"satellite", "epochs", "no message", "unhealthy", "up[m]", "along[m]", "across[m]", "clock[m]", "distance[m]",
              "worst[m]"});
    for (const SatelliteBroadcastQuality& s : r.satellites)
        p.row(w, {s.satellite, std::to_string(s.nEpochs), std::to_string(s.nWithoutMessage), std::to_string(s.nUnhealthy),
                  fixed(s.orbitRms[0], 2), fixed(s.orbitRms[1], 2), fixed(s.orbitRms[2], 2), fixed(s.clockRmsM, 2),
                  fixed(s.rangeRmsM, 2), std::isfinite(s.rangeRmsM) ? fixed(s.worstRangeM, 2) : "-"});
}

// =============================================================================
//  CSV files
// =============================================================================

void GnssQcAnalyzer::_writeOrbitTables(const OrbitQualityResult& r) const
{
    // A long file of orbits would be needlessly large, the curves are smooth.
    std::vector<std::pair<std::string, OrbitPoint>> points;
    for (const SatelliteOrbitQuality& s : r.satellites) {
        double next = -std::numeric_limits<double>::infinity();
        for (const OrbitPoint& x : s.points) {
            if (x.time.totalSeconds() < next) continue;
            points.emplace_back(s.satellite, x);
            next = x.time.totalSeconds() + STEP_S - 0.5;
        }
    }
    const auto satellite = [](const auto& x) { return x.first; };
    const auto time      = [](const auto& x) { return mjdGps(x.second.time); };
    {
        using S = SatelliteOrbitQuality;
        io::CsvTable t;
        t.addText("satellite", texts(r.satellites, [](const S& s) { return s.satellite; }));
        t.add("positions_percent", numbers(r.satellites, [&r](const S& s) { return percentOf(s.nPositions, r.epochs.size()); }));
        const char* rms[] = {"rms_up_m", "rms_along_m", "rms_across_m"};
        for (int k = 0; k < 3; ++k)
            t.add(rms[k], numbers(r.satellites, [k](const S& s) { return s.points.empty() ? NONE : s.rms[k]; }));
        t.add("sunlight_m2_kg", numbers(r.satellites, [](const S& s) { return s.points.empty() ? NONE : s.sunlight; }));
        t.addText("point_satellite", texts(points, satellite));
        t.add("point_mjd_gps", numbers(points, time));
        const char* axes[] = {"up_m", "along_m", "across_m"};
        for (int k = 0; k < 3; ++k) t.add(axes[k], numbers(points, [k](const auto& x) { return x.second.difference[k]; }));
        const auto wrong = unfold(r.satellites, [](const S& s) -> const auto& { return s.wrong; });
        t.addText("wrong_satellite", texts(wrong, satellite));
        t.add("wrong_mjd_gps", numbers(wrong, time));
        t.add("wrong_m", numbers(wrong, [](const auto& x) { return x.second.errorM; }));
        t.write(_table("orbits"));
    }
    if (points.empty()) return;
    {
        constexpr double DEG  = 180.0 / std::numbers::pi, TURN = 2.0 * std::numbers::pi, KM = 1000.0;
        const auto       turn = [](double a) { return DEG * (a - TURN * std::floor(a / TURN)); };
        const auto       add  = [&](io::CsvTable& t, const std::string& name, const auto& value) {
            t.add(name, numbers(points, [&value](const auto& x) { return value(x.second.elements); }));
        };
        using E = geodesy::OrbitElements;
        io::CsvTable t;
        t.addText("satellite", texts(points, satellite));
        t.add("mjd_gps", numbers(points, time));
        add(t, "semi_major_axis_km", [](const E& e) { return e.semiMajorAxis / KM; });
        add(t, "eccentricity", [](const E& e) { return e.eccentricity; });
        add(t, "inclination_deg", [](const E& e) { return DEG * e.inclination; });
        add(t, "node_deg", [&](const E& e) { return turn(e.node); });
        add(t, "perigee_deg", [&](const E& e) { return turn(e.perigee); });
        add(t, "argument_of_latitude_deg", [&](const E& e) {
            return turn(e.perigee + geodesy::convertAnomaly(e.meanAnomaly, e.eccentricity, geodesy::AnomalyKind::MEAN,
                                                            geodesy::AnomalyKind::TRUE));
        });
        t.write(_table("elements"));
    }
}

void GnssQcAnalyzer::_writeClockTable(const ClockQualityResult& r) const
{
    using S = SatelliteClockQuality;
    const auto satellite = [](const auto& x) { return x.first; };
    io::CsvTable t;
    t.addText("satellite", texts(r.satellites, [](const S& s) { return s.satellite; }));
    t.add("values_percent", numbers(r.satellites, [&r](const S& s) { return percentOf(s.nValues, r.nEpochs); }));
    t.add("offset_us", numbers(r.satellites, [](const S& s) { return s.offsetUs; }));
    t.add("drift_ns_day", numbers(r.satellites, [](const S& s) { return s.driftNsPerDay; }));
    t.add("noise_ns", numbers(r.satellites, [](const S& s) { return s.noiseNs; }));
    const auto curve = unfold(r.satellites, [](const S& s) -> const auto& { return s.curve; });
    t.addText("point_satellite", texts(curve, satellite));
    t.add("point_mjd_gps", numbers(curve, [](const auto& x) { return mjdGps(GpsTime{0, x.second.first}); }));
    t.add("point_ns", numbers(curve, [](const auto& x) { return x.second.second; }));
    const auto steps = unfold(r.satellites, [](const S& s) -> const auto& { return s.steps; });
    t.addText("jump_satellite", texts(steps, satellite));
    t.add("jump_mjd_gps", numbers(steps, [](const auto& x) { return mjdGps(x.second.time); }));
    t.add("jump_ns", numbers(steps, [](const auto& x) { return x.second.nanoseconds; }));
    t.add("jump_single", numbers(steps, [](const auto& x) { return x.second.single ? 1.0 : 0.0; }));
    const auto gaps = allGaps(r.satellites, r.gaps);
    t.addText("gap_satellite", texts(gaps, satellite));
    t.add("gap_start_mjd_gps", numbers(gaps, [](const auto& x) { return mjdGps(x.second.start); }));
    t.add("gap_end_mjd_gps", numbers(gaps, [](const auto& x) { return mjdGps(x.second.end); }));
    t.write(_table("clocks"));
}

void GnssQcAnalyzer::_writeBroadcastTable(const BroadcastQualityResult& r) const
{
    using S = SatelliteBroadcastQuality;
    io::CsvTable t;
    t.addText("satellite", texts(r.satellites, [](const S& s) { return s.satellite; }));
    const char* rms[]  = {"rms_up_m", "rms_along_m", "rms_across_m"};
    const char* axes[] = {"up_m", "along_m", "across_m"};
    for (int k = 0; k < 3; ++k) t.add(rms[k], numbers(r.satellites, [k](const S& s) { return s.orbitRms[k]; }));
    t.add("rms_clock_m", numbers(r.satellites, [](const S& s) { return s.clockRmsM; }));
    t.add("rms_distance_m", numbers(r.satellites, [](const S& s) { return s.rangeRmsM; }));
    t.add("no_message_percent", numbers(r.satellites, [](const S& s) { return percentOf(s.nWithoutMessage, s.nEpochs); }));
    t.add("unhealthy_percent", numbers(r.satellites, [](const S& s) { return percentOf(s.nUnhealthy, s.nEpochs); }));
    t.add("antennas", r.antennas ? 1.0 : 0.0);
    // Curves with a longer step, but large errors are all there.
    std::vector<std::pair<std::string, BroadcastError>> errors;
    for (const S& s : r.satellites) {
        double next = -std::numeric_limits<double>::infinity();
        for (const BroadcastError& e : s.errors) {
            const double now = e.time.totalSeconds();
            if (now < next && !(e.rangeM > m_cfg.gnssQc.limits.broadcastRangeM.warning)) continue;
            errors.emplace_back(s.satellite, e);
            if (now >= next) next = now + STEP_S - 0.5;
        }
    }
    t.addText("point_satellite", texts(errors, [](const auto& x) { return x.first; }));
    t.add("point_mjd_gps", numbers(errors, [](const auto& x) { return mjdGps(x.second.time); }));
    for (int k = 0; k < 3; ++k) t.add(axes[k], numbers(errors, [k](const auto& x) { return x.second.orbit[k]; }));
    t.add("clock_m", numbers(errors, [](const auto& x) { return x.second.clockM; }));
    t.add("distance_m", numbers(errors, [](const auto& x) { return x.second.rangeM; }));
    t.write(_table("navigation"));
}

} // namespace loki::gnss
