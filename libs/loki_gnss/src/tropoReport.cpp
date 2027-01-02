/**
 * @file tropoReport.cpp
 * @brief Protocol and CSV files of TropoAnalyzer.
 */
#include <loki/gnss/tropoAnalyzer.hpp>

#include "qcFormat.hpp"

#include <loki/io/csvTable.hpp>

#include <cmath>
#include <numbers>

using namespace loki;

namespace loki::gnss {

using qcreport::fixed;
using qcreport::mjdGps;
using qcreport::numbers;
using qcreport::timeText;

namespace {

constexpr double MM = 1000.0, DEG = 180.0 / std::numbers::pi, ZERO_C_K = 273.15;

} // namespace

void TropoAnalyzer::_writeProtocol(const TropoInputs& in, const TropoFindings& f) const
{
    const GnssConfig&    g = m_cfg.gnss;
    const TropoConfig&   t = m_cfg.tropo;
    qcreport::TextReport p(m_cfg.protocolsDir / ("tropo_" + g.station + "_protocol.txt"), "LOKI TROPOSPHERE FROM GNSS");

    // -- Inputs ---------------------------------------------------------------------
    p.fact("Observations", g.obsFile + (g.obsFiles.size() > 1 ? " and " + std::to_string(g.obsFiles.size() - 1)
                                                                  + " more" : ""));
    p.fact("Orbits", g.ppp.sp3File);
    p.fact("Clocks", g.ppp.clkFile);
    p.fact("Signal biases", in.products.osb.records.empty() ? "none, the codes are less accurate" : g.ppp.osbFile);
    p.fact("Antennas", in.products.antex.antennas.empty() ? "none, errors of several centimetres" : g.ppp.antexFile);
    p.fact("Pressure", in.meteo ? t.meteo.file : "none, so no wet delay and water vapour");
    p.fact("Span", timeText(f.epochs.front().time) + " to " + timeText(f.epochs.back().time) + " GPS time");
    std::string systems;
    for (const auto& s : g.constellations) systems += (systems.empty() ? "" : ", ") + s;
    p.fact("Satellites", systems + ", over " + fixed(g.elevationMaskDeg, 0) + " deg");

    // -- Station ---------------------------------------------------------------------
    p.section("STATION " + g.station);
    p.fact("Receiver", in.obs->receiver.receiverType);
    p.fact("Antenna", in.obs->receiver.antennaType);
    p.fact("Latitude, longitude", fixed(f.latitudeRad * DEG, 7) + "  " + fixed(f.longitudeRad * DEG, 7) + " deg");
    p.fact("Ellipsoidal height", fixed(f.heightM, 3) + " m");
    p.fact("X, Y, Z", fixed(f.markerEcefM.x(), 3) + "  " + fixed(f.markerEcefM.y(), 3) + "  "
                          + fixed(f.markerEcefM.z(), 3) + " m");
    if (f.usual)
        p.fact("Usual weather, GPT3", fixed(f.usual->pressureHpa, 1) + " hPa, "
                                          + fixed(f.usual->temperatureK - ZERO_C_K, 1) + " deg C, mean temperature "
                                          + fixed(f.usual->meanTempK, 1) + " K");
    p.fact("Start of computation", f.priorPressureHpa > 0.0
               ? fixed(f.priorPressureHpa, 1) + " hPa " + (f.priorMeasured ? "(measured)" : "(GPT3)") : "standard atmosphere");

    // -- Results ---------------------------------------------------------------------
    p.section("TROPOSPHERE, MEANS OF " + fixed(t.intervalMin, 0) + " MIN");
    p.line("ZTD = total zenith delay, +- its formal accuracy, real errors are about 4 times larger.");
    if (t.gradients) p.line("GN, GE = gradients to the north and east: positive = more delay in this direction.");
    if (in.meteo) {
        p.line("ZHD = hydrostatic delay from the pressure, ZWD = ZTD - ZHD, IWV = water vapour over the station.");
        p.line("Mean temperature Tm: " + f.meanTemperatureSource + ".");
    }
    p.line("");
    std::vector<int>         widths{20, 9, 6};
    std::vector<std::string> head{"Middle (GPS time)", "ZTD", "+-"}, units{"", "[mm]", "[mm]"};
    const auto               add = [&](int width, const std::string& name, const std::string& unit) {
        widths.push_back(width);
        head.push_back(name);
        units.push_back(unit);
    };
    if (t.gradients) {
        add(7, "GN", "[mm]");
        add(7, "GE", "[mm]");
    }
    if (in.meteo) {
        add(8, "P", "[hPa]");
        add(7, "Tm", "[K]");
        add(9, "ZHD", "[mm]");
        add(7, "ZWD", "[mm]");
        add(8, "IWV", "[kg/m2]");
    }
    add(0, "Satellites", "");
    p.row(widths, head);
    p.row(widths, units);
    for (const auto& i : f.intervals) {
        std::vector<std::string> cells{timeText(i.time), fixed(MM * i.ztdM, 1), fixed(MM * i.sigmaZtdM, 1)};
        if (t.gradients)
            for (const double x : {i.gradientM(0), i.gradientM(1)}) cells.push_back(fixed(MM * x, 2));
        if (in.meteo)
            for (const auto& x : {fixed(i.pressureHpa, 1), fixed(i.meanTempK, 1), fixed(MM * i.zhdM, 1),
                                  fixed(MM * i.zwdM, 1), fixed(i.iwvKgM2, 2)})
                cells.push_back(x);
        cells.push_back(fixed(i.meanSatellites, 1));
        p.row(widths, cells);
    }

    // -- Official solutions -------------------------------------------------------------
    for (const auto& c : f.comparisons) {
        p.section("COMPARED WITH " + c.reference.solution + ", STATION " + c.reference.station);
        p.fact("File", c.reference.file);
        const std::vector<int> w{24, 8, 9, 9, 0};
        p.row(w, {"LOKI minus " + c.reference.solution, "Count", "Mean", "Std", "Largest"});
        const auto row = [&](const std::string& name, const TropoAgreement& a, double unit, int decimals) {
            if (a.n == 0) return;
            p.row(w, {name, std::to_string(a.n), fixed(unit * a.mean, decimals), fixed(unit * a.std, decimals),
                      fixed(unit * a.largest, decimals)});
        };
        row("ZTD [mm]", c.ztdM, MM, 1);
        if (t.gradients) {
            row("Gradient north [mm]", c.gradientNorthM, MM, 2);
            row("Gradient east [mm]", c.gradientEastM, MM, 2);
        }
        row("IWV [kg/m2]", c.iwvKgM2, 1.0, 2);
    }
    p.finish();
}

void TropoAnalyzer::_writeTables(const TropoFindings& f) const
{
    const auto path = [this](const std::string& name) {
        return m_cfg.csvDir / ("tropo_" + m_cfg.gnss.station + "_" + name + ".csv");
    };
    const bool gradients = m_cfg.tropo.gradients;
    {
        std::vector<PppResult> valid;
        for (const auto& e : f.epochs)
            if (e.valid) valid.push_back(e);
        loki::io::CsvTable t;
        t.add("mjd_gps", numbers(valid, [](const auto& e) { return mjdGps(e.time); }));
        t.add("ztd_mm", numbers(valid, [](const auto& e) { return MM * e.ztdTotalM; }));
        t.add("sigma_ztd_mm", numbers(valid, [](const auto& e) { return MM * e.sigmaZtdM; }));
        if (gradients) {
            t.add("gradient_n_mm", numbers(valid, [](const auto& e) { return MM * e.gradientM(0); }));
            t.add("gradient_e_mm", numbers(valid, [](const auto& e) { return MM * e.gradientM(1); }));
            t.add("sigma_gradient_n_mm", numbers(valid, [](const auto& e) { return MM * e.sigmaGradientM(0); }));
            t.add("sigma_gradient_e_mm", numbers(valid, [](const auto& e) { return MM * e.sigmaGradientM(1); }));
        }
        t.add("satellites", numbers(valid, [](const auto& e) { return static_cast<double>(e.nSats); }));
        for (const auto& c : f.comparisons) {
            // Only the span of the observations, a file of EUREF has a whole week.
            constexpr double                 MARGIN_S = 3600.0;
            std::vector<TropoReferenceEpoch> near;
            for (const auto& r : c.reference.epochs)
                if (r.time.totalSeconds() > f.epochs.front().time.totalSeconds() - MARGIN_S
                    && r.time.totalSeconds() < f.epochs.back().time.totalSeconds() + MARGIN_S) near.push_back(r);
            const std::string name = c.reference.solution;
            t.add(name + "_mjd_gps", numbers(near, [](const auto& e) { return mjdGps(e.time); }));
            t.add(name + "_ztd_mm", numbers(near, [](const auto& e) { return MM * e.ztdM; }));
            t.add(name + "_gradient_n_mm", numbers(near, [](const auto& e) { return MM * e.gradientNorthM; }));
            t.add(name + "_gradient_e_mm", numbers(near, [](const auto& e) { return MM * e.gradientEastM; }));
            t.add(name + "_iwv_kg_m2", numbers(near, [](const auto& e) { return e.iwvKgM2; }));
        }
        t.write(path("epochs"));
    }
    {
        const auto&        list = f.intervals;
        loki::io::CsvTable t;
        t.add("mjd_gps", numbers(list, [](const auto& i) { return mjdGps(i.time); }));
        t.add("ztd_mm", numbers(list, [](const auto& i) { return MM * i.ztdM; }));
        t.add("sigma_ztd_mm", numbers(list, [](const auto& i) { return MM * i.sigmaZtdM; }));
        t.add("scatter_mm", numbers(list, [](const auto& i) { return MM * i.scatterM; }));
        t.add("gradient_n_mm", numbers(list, [](const auto& i) { return MM * i.gradientM(0); }));
        t.add("gradient_e_mm", numbers(list, [](const auto& i) { return MM * i.gradientM(1); }));
        t.add("pressure_hpa", numbers(list, [](const auto& i) { return i.pressureHpa; }));
        t.add("temperature_c", numbers(list, [](const auto& i) { return i.temperatureK - ZERO_C_K; }));
        t.add("mean_temperature_k", numbers(list, [](const auto& i) { return i.meanTempK; }));
        t.add("zhd_mm", numbers(list, [](const auto& i) { return MM * i.zhdM; }));
        t.add("zwd_mm", numbers(list, [](const auto& i) { return MM * i.zwdM; }));
        t.add("iwv_kg_m2", numbers(list, [](const auto& i) { return i.iwvKgM2; }));
        t.add("satellites", numbers(list, [](const auto& i) { return i.meanSatellites; }));
        t.add("interval_min", m_cfg.tropo.intervalMin);
        for (const auto& c : f.comparisons) {
            const std::string name = c.reference.solution;
            t.add(name + "_mjd_gps", numbers(c.differences, [](const auto& d) { return mjdGps(d.time); }));
            t.add(name + "_difference_ztd_mm", numbers(c.differences, [](const auto& d) { return MM * d.ztdM; }));
            t.add(name + "_difference_iwv_kg_m2", numbers(c.differences, [](const auto& d) { return d.iwvKgM2; }));
        }
        t.write(path("intervals"));
    }
}

} // namespace loki::gnss
