/**
 * @file gnssQcReport.cpp
 * @brief Protocol and CSV files of GnssQcAnalyzer.
 */
#include <loki/gnss/gnssQcAnalyzer.hpp>

#include "qcFormat.hpp"

#include <loki/core/exceptions.hpp>
#include <loki/core/logger.hpp>
#include <loki/gnss/signalBands.hpp>
#include <loki/io/csvTable.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <fstream>
#include <functional>

using namespace loki;

namespace loki::gnss {

using qcreport::fixed;
using qcreport::mjdGps;

namespace {

constexpr std::size_t WIDTH    = 110;
constexpr std::size_t MAX_ROWS = 300;       // of a list in the protocol; the CSV files have all rows
constexpr double      NONE     = std::numeric_limits<double>::quiet_NaN();

/// "2024-03-15 12:00:30" in GPS time.
std::string timeText(const GpsTime& t)
{
    using namespace std::chrono;
    const auto whole = static_cast<long long>(std::floor(t.sow + 0.5e-3));
    const auto day   = sys_days{year{1980} / January / 6} + days{7LL * t.week + whole / 86400};
    const year_month_day date{day};
    const long long      s = whole % 86400;
    const auto           two = [](long long v) { return (v < 10 ? "0" : "") + std::to_string(v); };
    std::string out = std::to_string(static_cast<int>(date.year())) + "-"
                    + two(static_cast<unsigned>(date.month())) + "-" + two(static_cast<unsigned>(date.day()))
                    + " " + two(s / 3600) + ":" + two(s / 60 % 60) + ":" + two(s % 60);
    const double rest = t.sow - static_cast<double>(whole);
    if (rest > 1.0e-3) out += fixed(rest, 3).substr(1);
    return out;
}

std::string percent(std::size_t part, std::size_t whole)
{
    return whole == 0 ? "-" : fixed(100.0 * static_cast<double>(part) / static_cast<double>(whole), 1);
}

/// Tables of a text file with columns of a fixed width.
class TextReport {
public:
    TextReport(const std::filesystem::path& path, const std::string& title) : m_path(path)
    {
        std::filesystem::create_directories(path.parent_path());
        m_file.open(path);
        if (!m_file.is_open()) throw IoException("Cannot write " + path.string());
        m_file << std::left << std::string(WIDTH, '=') << "\n  " << title << "\n" << std::string(WIDTH, '=') << "\n";
    }
    void finish()
    {
        m_file << "\n" << std::string(WIDTH, '=') << "\n";
        m_file.close();
        if (m_file.fail()) throw IoException("Cannot write " + m_path.string());
        LOKI_INFO("Protocol written to " + m_path.string());
    }
    void section(const std::string& title)
    {
        m_file << "\n  " << title << "\n  " << std::string(WIDTH - 2, '-') << "\n";
    }
    void fact(const std::string& name, const std::string& value)
    {
        m_file << "  " << std::setw(22) << name << " : " << value << "\n";
    }
    void line(const std::string& text) { m_file << "  " << text << "\n"; }
    void row(const std::vector<int>& widths, const std::vector<std::string>& cells)
    {
        m_file << "  ";
        for (std::size_t i = 0; i < cells.size(); ++i)
            m_file << std::setw(i + 1 < cells.size() ? widths[i] : 0) << cells[i] << (i + 1 < cells.size() ? " " : "");
        m_file << "\n";
    }

private:
    std::filesystem::path m_path;
    std::ofstream         m_file;
};

std::string orMissing(const std::string& text) { return text.empty() ? "missing" : text; }

} // namespace

// =============================================================================
//  Protocol
// =============================================================================

void GnssQcAnalyzer::_writeProtocol(const ObsFile& obs, const ObsQualityResult& r,
                                    const std::vector<QcCheck>& checks) const
{
    TextReport p(m_cfg.protocolsDir / ("gnss_qc_" + m_cfg.gnss.station + "_protocol.txt"),
                 "LOKI GNSS QUALITY CONTROL -- OBSERVATIONS");

    p.fact("OBS file", m_cfg.gnss.obsFile
                       + (m_cfg.gnss.obsFiles.size() > 1
                          ? " and " + std::to_string(m_cfg.gnss.obsFiles.size() - 1) + " more" : ""));
    p.fact("NAV file", m_cfg.gnss.navFile.empty() ? "none" : m_cfg.gnss.navFile);
    p.fact("RINEX version", obs.rinexVersion);
    p.fact("Marker", orMissing(obs.receiver.markerName));
    p.fact("Receiver", orMissing(obs.receiver.receiverType));
    p.fact("Antenna", orMissing(obs.receiver.antennaType) + ", height " + fixed(obs.receiver.antDeltaH, 4) + " m");
    p.fact("First epoch", timeText(r.epochs.front().time) + " GPS time");
    p.fact("Last epoch", timeText(r.epochs.back().time) + " GPS time");
    p.fact("Interval", fixed(r.intervalS, 3) + " s");
    p.fact("Elevation mask", fixed(m_cfg.gnss.elevationMaskDeg, 1) + " deg");
    if (r.hasPosition)
        p.fact("Computed position", fixed(r.position[0], 0) + "  " + fixed(r.position[1], 0) + "  "
               + fixed(r.position[2], 0) + " m ECEF, from codes, accurate to tens of metres");
    if (std::isfinite(r.headerDistanceM))
        p.fact("Position in header", fixed(r.headerDistanceM, 0) + " m from the computed one");
    if (!r.hasElevations)
        p.line("Without the NAV file the elevations are unknown: missing satellites are not found, all data are used.");

    p.section("VERDICT: " + verdictName(worstVerdict(checks)));
    for (const auto& c : checks) p.row({24, 9, 0}, {c.name, verdictName(c.verdict), c.reason});

    p.section("CONSTELLATIONS, data over the elevation mask");
    const std::vector<int> ws{10, 11, 10, 10, 9, 12, 9, 0};
    p.row(ws, {"system", "satellites", "expected", "recorded", "[%]", "complete", "[%]", "interruptions"});
    for (const auto& s : r.systems)
        p.row(ws, {systemConfigName(s.system), std::to_string(s.nSatellites),
                   r.hasElevations ? std::to_string(s.nExpected) : "-", std::to_string(s.nObserved),
                   percent(s.nObserved, s.nExpected), std::to_string(s.nComplete), percent(s.nComplete, s.nExpected),
                   std::to_string(s.nInterruptions)});
    p.line("");
    p.line("Complete = code and phase on two frequencies, or on one when the satellite never gave more.");

    p.section("SIGNALS, data over the elevation mask");
    const std::vector<int> wg{8, 10, 10, 9, 10, 9, 13, 11, 0};
    p.row(wg, {"signal", "expected", "codes", "[%]", "phases", "[%]", "multipath[m]", "[dB-Hz]",
               "[dB-Hz] over " + fixed(ObsQuality::HIGH_ELEVATION_DEG, 0) + " deg"});
    for (const auto& s : r.signals)
        p.row(wg, {systemLetter(s.system) + s.name, r.hasElevations ? std::to_string(s.nExpected) : "-",
                   std::to_string(s.nCode), percent(s.nCode, s.nExpected), std::to_string(s.nPhase),
                   percent(s.nPhase, s.nExpected), fixed(s.overMask.multipath(), 3),
                   fixed(s.overMask.strength(), 1), fixed(s.high.strength(), 1)});
    p.line("");
    p.line("Multipath = RMS of the code minus phases free of the ionosphere, with the noise of the code. Its mean in");
    p.line("every arc is removed, so a constant part cannot be seen. Receivers that smooth the code have small values.");

    p.section("GAPS OF THE WHOLE FILE: " + std::to_string(r.gaps.size()) + ", missing epochs: "
              + std::to_string(r.nExpectedEpochs - r.nEpochs));
    for (std::size_t i = 0; i < std::min(MAX_ROWS, r.gaps.size()); ++i)
        p.line(timeText(r.gaps[i].start) + "  to  " + timeText(r.gaps[i].end) + "   "
               + std::to_string(r.gaps[i].missingEpochs) + " epochs");

    p.section("JUMPS OF THE RECEIVER CLOCK: " + std::to_string(r.clockJumps.size()));
    for (std::size_t i = 0; i < std::min(MAX_ROWS, r.clockJumps.size()); ++i)
        p.line(timeText(r.clockJumps[i].time) + "   " + fixed(r.clockJumps[i].milliseconds, 3) + " ms, "
               + (r.clockJumps[i].codeOnly ? "only in the codes" : "in codes and phases"));

    p.section("INTERRUPTIONS OF THE PHASE: " + std::to_string(r.interruptions.size()) + " at all elevations");
    p.line("gap = satellite missing, reported = loss of lock reported by the receiver, slip = jump found between two bands");
    p.line("");
    const std::vector<int> wi{24, 10, 10, 12, 0};
    p.row(wi, {"first epoch after", "satellite", "kind", "length[s]", "elevation[deg]"});
    for (std::size_t i = 0; i < std::min(MAX_ROWS, r.interruptions.size()); ++i) {
        const Interruption& x = r.interruptions[i];
        p.row(wi, {timeText(x.time), x.satellite, interruptionName(x.kind),
                   x.kind == InterruptionKind::GAP ? fixed(x.durationS, 1) : "-", fixed(x.elevationDeg, 1)});
    }
    if (r.interruptions.size() > MAX_ROWS) p.line("... the rest is in the CSV file");
    p.finish();
}

// =============================================================================
//  CSV files
// =============================================================================

void GnssQcAnalyzer::_writeTables(const ObsQualityResult& r) const
{
    const auto path = [this](const std::string& table) {
        return m_cfg.csvDir / ("gnss_qc_" + m_cfg.gnss.station + "_" + table + ".csv");
    };
    const auto numbers = [](const auto& list, const auto& value) {
        std::vector<double> out;
        out.reserve(list.size());
        for (const auto& x : list) out.push_back(value(x));
        return out;
    };
    const auto texts = [](const auto& list, const auto& value) {
        std::vector<std::string> out;
        out.reserve(list.size());
        for (const auto& x : list) out.push_back(value(x));
        return out;
    };

    {
        io::CsvTable t;
        t.add("mjd_gps", numbers(r.epochs, [](const EpochQuality& e) { return mjdGps(e.time); }));
        for (const auto& s : r.systems) {
            std::string name = systemConfigName(s.system);
            std::transform(name.begin(), name.end(), name.begin(),
                           [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            t.add(name, numbers(r.epochs, [&s](const EpochQuality& e) {
                const auto it = e.satellites.find(s.system);
                return it == e.satellites.end() ? 0.0 : static_cast<double>(it->second);
            }));
        }
        t.add("clock_ms", numbers(r.epochs, [](const EpochQuality& e) { return e.clockS * 1000.0; }));
        t.add("jump_mjd_gps", numbers(r.clockJumps, [](const ClockJump& j) { return mjdGps(j.time); }));
        t.add("jump_ms", numbers(r.clockJumps, [](const ClockJump& j) { return j.milliseconds; }));
        t.add("jump_code_only", numbers(r.clockJumps, [](const ClockJump& j) { return j.codeOnly ? 1.0 : 0.0; }));
        t.write(path("epochs"));
    }
    {
        io::CsvTable t;
        t.addText("satellite", texts(r.tracked, [](const TrackedArc& a) { return a.satellite; }));
        t.add("start_mjd_gps", numbers(r.tracked, [](const TrackedArc& a) { return mjdGps(a.start); }));
        t.add("end_mjd_gps", numbers(r.tracked, [](const TrackedArc& a) { return mjdGps(a.end); }));
        t.addText("visible_satellite", texts(r.visible, [](const VisibleArc& a) { return a.satellite; }));
        t.add("visible_start_mjd_gps", numbers(r.visible, [](const VisibleArc& a) { return mjdGps(a.start); }));
        t.add("visible_end_mjd_gps", numbers(r.visible, [](const VisibleArc& a) { return mjdGps(a.end); }));
        t.addText("interruption_satellite", texts(r.interruptions, [](const Interruption& x) { return x.satellite; }));
        t.add("interruption_mjd_gps", numbers(r.interruptions, [](const Interruption& x) { return mjdGps(x.time); }));
        t.addText("interruption_kind", texts(r.interruptions, [](const Interruption& x) { return interruptionName(x.kind); }));
        t.add("interruption_length_s", numbers(r.interruptions, [](const Interruption& x) { return x.durationS; }));
        t.add("interruption_elevation_deg", numbers(r.interruptions, [](const Interruption& x) { return x.elevationDeg; }));
        t.add("gap_start_mjd_gps", numbers(r.gaps, [](const FileGap& g) { return mjdGps(g.start); }));
        t.add("gap_end_mjd_gps", numbers(r.gaps, [](const FileGap& g) { return mjdGps(g.end); }));
        t.add("mask_deg", m_cfg.gnss.elevationMaskDeg);
        t.write(path("tracking"));
    }
    {
        const auto ratio = [](std::size_t part, std::size_t whole) {
            return whole == 0 ? NONE : 100.0 * static_cast<double>(part) / static_cast<double>(whole);
        };
        io::CsvTable t;
        t.addText("signal", texts(r.signals, [](const SignalQuality& s) { return systemLetter(s.system) + s.name; }));
        t.add("codes_percent", numbers(r.signals, [&](const SignalQuality& s) { return ratio(s.nCode, s.nExpected); }));
        t.add("phases_percent", numbers(r.signals, [&](const SignalQuality& s) { return ratio(s.nPhase, s.nExpected); }));
        t.add("codes", numbers(r.signals, [](const SignalQuality& s) { return static_cast<double>(s.nCode); }));
        t.add("multipath_m", numbers(r.signals, [](const SignalQuality& s) { return s.overMask.multipath(); }));
        t.add("strength_dbhz", numbers(r.signals, [](const SignalQuality& s) { return s.overMask.strength(); }));
        std::vector<std::string> names;
        std::vector<double>      elevation, multipath, strength;
        for (const auto& s : r.signals)
            for (int e = 0; e < SignalQuality::ELEVATION_BINS; ++e) {
                const SignalCell ring = s.ring(e);
                if (ring.nMultipath == 0 && ring.nStrength == 0) continue;
                names.push_back(systemLetter(s.system) + s.name);
                elevation.push_back(90.0 / SignalQuality::ELEVATION_BINS * (e + 0.5));
                multipath.push_back(ring.multipath());
                strength.push_back(ring.strength());
            }
        t.addText("ring_signal", names);
        t.add("ring_elevation_deg", elevation);
        t.add("ring_multipath_m", multipath);
        t.add("ring_strength_dbhz", strength);
        t.write(path("signals"));
    }
    if (!r.hasElevations) return;
    {
        std::vector<std::string> names;
        std::vector<double>      elevation, azimuth, multipath, strength;
        for (const auto& s : r.signals)
            for (std::size_t i = 0; i < s.sky.size(); ++i) {
                if (s.sky[i].nMultipath == 0 && s.sky[i].nStrength == 0) continue;
                names.push_back(systemLetter(s.system) + s.name);
                elevation.push_back(90.0 / SignalQuality::ELEVATION_BINS
                                    * (static_cast<double>(i / SignalQuality::AZIMUTH_BINS) + 0.5));
                azimuth.push_back(360.0 / SignalQuality::AZIMUTH_BINS
                                  * (static_cast<double>(i % SignalQuality::AZIMUTH_BINS) + 0.5));
                multipath.push_back(s.sky[i].multipath());
                strength.push_back(s.sky[i].strength());
            }
        io::CsvTable t;
        t.addText("signal", names);
        t.add("elevation_deg", elevation);
        t.add("azimuth_deg", azimuth);
        t.add("multipath_m", multipath);
        t.add("strength_dbhz", strength);
        t.write(path("directions"));
    }
}

} // namespace loki::gnss
