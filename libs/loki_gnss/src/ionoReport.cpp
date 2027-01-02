/**
 * @file ionoReport.cpp
 * @brief Protocol and CSV files of IonoAnalyzer.
 */
#include <loki/gnss/ionoAnalyzer.hpp>

#include "qcFormat.hpp"

#include <loki/gnss/signalBands.hpp>
#include <loki/io/csvTable.hpp>

#include <algorithm>
#include <cmath>

using namespace loki;

namespace loki::gnss {

using qcreport::fixed;
using qcreport::mjdGps;
using qcreport::numbers;
using qcreport::texts;
using qcreport::timeText;

namespace {

constexpr double L1_HZ = 1575.42e6, TECU_TERM = 40.308e16;
constexpr double L1_M_PER_TECU = TECU_TERM / (L1_HZ * L1_HZ);

} // namespace

void IonoAnalyzer::_writeProtocol(const IonoInputs& in, const IonoFindings& f) const
{
    const GnssConfig&       g = m_cfg.gnss;
    const IonoConfig&       c = m_cfg.iono;
    const StationTecResult& t = f.tec;
    qcreport::TextReport    p(m_cfg.protocolsDir / ("iono_" + g.station + "_protocol.txt"), "LOKI IONOSPHERE FROM GNSS");

    // -- Inputs ---------------------------------------------------------------------
    p.fact("Observations", g.obsFile + (g.obsFiles.size() > 1 ? " and " + std::to_string(g.obsFiles.size() - 1)
                                                                  + " more" : ""));
    p.fact("Navigation messages", g.navFile);
    p.fact("Signal biases", g.ppp.osbFile);
    if (c.ionexFiles.empty()) p.fact("Maps to compare", "none");
    for (const auto& file : c.ionexFiles) p.fact("Maps to compare", file);
    p.fact("Span", timeText(in.obs->epochs.front().time) + " to " + timeText(in.obs->epochs.back().time) + " GPS time");
    std::string systems;
    for (const auto& b : t.biases) systems += (systems.empty() ? "" : ", ") + systemConfigName(b.system);
    p.fact("Satellites", systems + ", over " + fixed(g.elevationMaskDeg, 0) + " deg");
    p.fact("Ionosphere", "one thin layer " + fixed(c.shellHeightKm, 0) + " km over the Earth, slant to vertical: "
                             + (c.mapping == "mslm" ? "MSLM as CODE" : "plain layer"));

    // -- Station ---------------------------------------------------------------------
    p.section("STATION " + g.station);
    p.fact("Receiver", in.obs->receiver.receiverType);
    p.fact("Latitude, longitude", fixed(t.latDeg, 4) + "  " + fixed(t.lonDeg, 4) + " deg, "
                                      + (t.fromCodes ? "computed from the codes" : "from the header"));
    p.fact("Parts of satellites", std::to_string(t.arcs.size()) + " without an interruption, "
                                      + std::to_string(t.nShortArcs) + " shorter than " + fixed(c.minArcMin, 0)
                                      + " min left out");
    p.fact("Interruptions", std::to_string(t.nInterruptions) + " of the phase");
    if (!t.withoutBias.empty()) {
        std::string list;
        for (const auto& s : t.withoutBias) list += " " + s;
        p.fact("Left out, no bias", list.substr(1));
    }
    p.fact("Residuals", fixed(t.residualTecu, 2) + " TECU of slant TEC against the smooth ionosphere");

    // -- Biases ------------------------------------------------------------------------
    p.section("BIAS OF THE RECEIVER");
    p.line("Difference of delays of two signals in the receiver, +- its formal accuracy.");
    p.line("Maps = the value in the header of the IONEX file. On a stormy day the estimate can differ by 1 ns,");
    p.line("then all TEC is shifted; iono.receiver_bias = \"maps\" takes the value of the maps.");
    p.line("");
    const std::vector<int> wb{14, 12, 10, 8, 10, 0};
    p.row(wb, {"Constellation", "Signals", "Bias [ns]", "+-", "Maps [ns]", "TEC of 1 ns [TECU]"});
    for (std::size_t i = 0; i < t.biases.size(); ++i) {
        const auto& b = t.biases[i];
        p.row(wb, {systemConfigName(b.system), b.code1 + "-" + b.code2, fixed(b.ns, 2), b.given ? "given" : fixed(b.sigmaNs, 2),
                   fixed(f.biasMapNs[i], 2), fixed(b.tecuPerNs, 2)});
    }

    // -- Comparison --------------------------------------------------------------------
    if (f.zenith.n > 0 || f.samples.n > 0) {
        p.section("COMPARED WITH THE MAPS");
        p.line("Station minus map. The maps themselves have errors of about 2 TECU.");
        p.line("");
        const std::vector<int> w{30, 8, 9, 9, 0};
        p.row(w, {"Vertical TEC [TECU]", "Count", "Mean", "RMS", "Largest"});
        const auto row = [&](const std::string& name, const TecAgreement& a) {
            p.row(w, {name, std::to_string(a.n), fixed(a.mean, 2), fixed(a.rms, 2), fixed(a.largest, 2)});
        };
        row("Over the station", f.zenith);
        row("On the signals", f.samples);
    }

    // -- Disturbances --------------------------------------------------------------------
    p.section("DISTURBANCES");
    p.line("ROTI = scatter of the rate of TEC in " + fixed(c.sampleS / 60.0, 1) + " min. Over " + fixed(c.rotiLimit, 2)
           + " TECU/min the ionosphere is disturbed.");
    p.line("");
    p.fact("Sudden changes", std::to_string(t.nFastChanges) + " jumps of TEC that are not cycle slips");
    if (f.nRoti == 0) {
        p.line("Not computed, the step of the observations or of the results does not allow it.");
    } else {
        p.fact("Disturbed", std::to_string(f.nDisturbed) + " of " + std::to_string(f.nRoti) + " values, "
                                + fixed(100.0 * static_cast<double>(f.nDisturbed) / static_cast<double>(f.nRoti), 2) + " %");
        const TecSample* worst = nullptr;
        const TecArc*    of    = nullptr;
        for (const auto& a : t.arcs)
            for (const auto& s : a.samples)
                if (std::isfinite(s.roti) && (worst == nullptr || s.roti > worst->roti)) { worst = &s; of = &a; }
        p.fact("Largest", fixed(worst->roti, 2) + " TECU/min, " + of->satellite + " at " + timeText(worst->time)
                              + ", elevation " + fixed(worst->elevationDeg, 0) + " deg");
    }

    // -- Results ---------------------------------------------------------------------
    p.section("VERTICAL TEC OVER THE STATION");
    p.line("1 TECU = 10^16 electrons over 1 m2. L1 = delay of a vertical signal on L1. The accuracy is formal, the real");
    p.line("one is about 1 to 2 TECU. North and east: change of TEC with one degree of latitude and longitude.");
    p.line("");
    const std::vector<int> w{20, 8, 6, 8, 9, 9, 8, 0};
    p.row(w, {"Time (GPS time)", "VTEC", "+-", "Maps", "North", "East", "L1 [m]", "Samples"});
    for (std::size_t i = 0; i < t.zenith.size(); ++i) {
        const auto& z = t.zenith[i];
        p.row(w, {timeText(z.time), fixed(z.vtecTecu, 2), fixed(z.sigmaTecu, 2), fixed(f.zenithMapTecu[i], 2),
                  fixed(z.northTecu, 2), fixed(z.eastTecu, 2), fixed(L1_M_PER_TECU * z.vtecTecu, 2),
                  std::to_string(z.nSamples)});
    }

    // -- Satellites ---------------------------------------------------------------------
    p.section("SATELLITES");
    p.line("Codes = scatter of the codes against the phases, level = expected error of the mean of the codes,");
    p.line("change = correction of the level by the adjustment. All in TECU of slant TEC.");
    p.line("");
    const std::vector<int> wa{5, 20, 20, 7, 7, 8, 9, 0};
    p.row(wa, {"Sat", "From", "To", "Codes", "Level", "Change", "STEC min", "STEC max"});
    for (const auto& a : t.arcs) {
        const auto [low, high] = std::minmax_element(a.samples.begin(), a.samples.end(),
            [](const TecSample& x, const TecSample& y) { return x.stecTecu < y.stecTecu; });
        p.row(wa, {a.satellite, timeText(a.start), timeText(a.end), fixed(a.codeScatterTecu, 1),
                   fixed(a.levelSigmaTecu, 2), fixed(a.levelChangeTecu, 2), fixed(low->stecTecu, 1),
                   fixed(high->stecTecu, 1)});
    }
    p.finish();
}

void IonoAnalyzer::_writeTables(const IonoFindings& f) const
{
    const StationTecResult& t = f.tec;
    {
        io::CsvTable csv;
        csv.add("mjd_gps", numbers(t.zenith, [](const ZenithTec& z) { return mjdGps(z.time); }));
        csv.add("vtec_tecu", numbers(t.zenith, [](const ZenithTec& z) { return z.vtecTecu; }));
        csv.add("sigma_tecu", numbers(t.zenith, [](const ZenithTec& z) { return z.sigmaTecu; }));
        csv.add("north_tecu_deg", numbers(t.zenith, [](const ZenithTec& z) { return z.northTecu; }));
        csv.add("east_tecu_deg", numbers(t.zenith, [](const ZenithTec& z) { return z.eastTecu; }));
        csv.add("map_tecu", f.zenithMapTecu);
        csv.addText("bias_system", texts(t.biases, [](const ReceiverBias& b) { return systemConfigName(b.system); }));
        csv.addText("bias_signals", texts(t.biases, [](const ReceiverBias& b) { return b.code1 + "-" + b.code2; }));
        csv.add("bias_ns", numbers(t.biases, [](const ReceiverBias& b) { return b.ns; }));
        csv.add("bias_sigma_ns", numbers(t.biases, [](const ReceiverBias& b) { return b.sigmaNs; }));
        csv.add("bias_map_ns", f.biasMapNs);
        csv.write(_table("vertical"));
    }
    io::CsvTable             csv;
    std::vector<std::string> names;
    std::vector<double>      arc, map;
    std::vector<TecSample>   all;
    for (std::size_t i = 0; i < t.arcs.size(); ++i)
        for (std::size_t k = 0; k < t.arcs[i].samples.size(); ++k) {
            names.push_back(t.arcs[i].satellite);
            arc.push_back(static_cast<double>(i + 1));
            all.push_back(t.arcs[i].samples[k]);
            map.push_back(f.samplesMapTecu[i][k]);
        }
    csv.addText("satellite", names);
    csv.add("part", arc);
    csv.add("mjd_gps", numbers(all, [](const TecSample& s) { return mjdGps(s.time); }));
    csv.add("elevation_deg", numbers(all, [](const TecSample& s) { return s.elevationDeg; }));
    csv.add("azimuth_deg", numbers(all, [](const TecSample& s) { return s.azimuthDeg; }));
    csv.add("pierce_lat_deg", numbers(all, [](const TecSample& s) { return s.pierce.latDeg; }));
    csv.add("pierce_lon_deg", numbers(all, [](const TecSample& s) { return s.pierce.lonDeg; }));
    csv.add("stec_tecu", numbers(all, [](const TecSample& s) { return s.stecTecu; }));
    csv.add("vtec_tecu", numbers(all, [](const TecSample& s) { return s.vtecTecu; }));
    csv.add("map_tecu", map);
    csv.add("roti_tecu_min", numbers(all, [](const TecSample& s) { return s.roti; }));
    csv.add("station_lat_deg", t.geocentricLatDeg);
    csv.add("station_lon_deg", t.lonDeg);
    csv.add("roti_limit", m_cfg.iono.rotiLimit);
    csv.write(_table("signals"));
    LOKI_INFO("CSV files written to " + m_cfg.csvDir.string());
}

} // namespace loki::gnss
