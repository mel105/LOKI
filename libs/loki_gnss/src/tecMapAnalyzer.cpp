/**
 * @file tecMapAnalyzer.cpp
 * @brief Task "map" of loki_iono: computation, protocol, CSV and IONEX files.
 */
#include <loki/gnss/tecMapAnalyzer.hpp>

#include "qcFormat.hpp"
#include "tecDifferences.hpp"

#include <loki/gnss/gnssUtils.hpp>
#include <loki/gnss/ionexFile.hpp>
#include <loki/io/csvTable.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <set>

using namespace loki;

namespace loki::gnss {

using qcreport::fixed;
using qcreport::mjdGps;
using qcreport::timeText;

namespace {

constexpr double                NONE = std::numeric_limits<double>::quiet_NaN();
constexpr std::array<double, 4> POWERS{1.0, 2.0, 3.0, 5.0};      // compared in the protocol
constexpr double                SAMPLE_GAP = 1.5;                // of the step of the samples
constexpr double                ENDS = 0.5;                      // of the same step, a map can be outside of them
constexpr double                DAY_S = 86400.0;
const std::string               GLOBAL = "global maps";

std::string idwName(double power) { return "IDW, power " + fixed(power, 1); }

std::string describe(const IonoMapConfig& c, TecMethod method)
{
    switch (method) {
        case TecMethod::IDW:     return idwName(c.idwPower);
        case TecMethod::TPS:     return "TPS, smoothed";
        case TecMethod::KRIGING: return "kriging with a slope";
    }
    return {};
}

} // namespace

TecMapAnalyzer::TecMapAnalyzer(const IonoAppConfig& cfg) : m_cfg(cfg) {}

std::string TecMapAnalyzer::_name() const
{
    const GpsTime     day  = gpsTimeFromCalendar(m_cfg.gnss.year, 1, 1, 0, 0, 0.0);
    const std::string text = timeText(shiftTime(day, DAY_S * (m_cfg.gnss.doy - 1)));
    return "iono_map_" + text.substr(0, 4) + text.substr(5, 2) + text.substr(8, 2);
}

std::filesystem::path TecMapAnalyzer::_table(const std::string& name) const
{
    return m_cfg.csvDir / (_name() + "_" + name + ".csv");
}

TecMapFindings TecMapAnalyzer::run(const std::vector<NamedStationTec>& stations, const std::vector<std::string>& failed,
                                   const IonexFile* maps) const
{
    const IonoMapConfig& c      = m_cfg.iono.map;
    const TecMethod      method = tecMethodFromString(c.method);
    std::vector<TecStation> named;
    double first = std::numeric_limits<double>::infinity(), last = -first;
    GpsTime origin{};
    for (const auto& s : stations) {
        named.push_back({s.name, &s.tec});
        for (const auto& a : s.tec.arcs) {
            if (a.start.totalSeconds() < first) origin = a.start;
            first = std::min(first, a.start.totalSeconds());
            last  = std::max(last, a.end.totalSeconds());
        }
    }
    // Whole steps from the midnight.
    const double         step  = 60.0 * c.stepMin, ends = ENDS * m_cfg.iono.sampleS;
    const double         night = std::floor(first / DAY_S) * DAY_S;
    std::vector<GpsTime> times;
    for (double t = night + std::ceil((first - ends - night) / step - 1.0e-6) * step; t <= last + ends + 1.0e-6; t += step)
        times.push_back(shiftTime(origin, t - first));

    LOKI_INFO("Interpolating TEC of " + std::to_string(stations.size()) + " stations...");
    const TecMapper mapper(named, times, c, SAMPLE_GAP * m_cfg.iono.sampleS);
    TecMapFindings  f;
    f.epochs    = mapper.epochs();
    f.variogram = mapper.variogram();
    f.smoothing = mapper.smoothing();

    std::map<std::string, TecDifferences> checks;
    TecDifferences                        backward, againstGlobal;
    std::vector<double> powers;
    for (const double power : POWERS)
        if (idwName(power) != idwName(c.idwPower)) powers.push_back(power);
    for (std::size_t k = 0; k < f.epochs.size(); ++k) {
        const TecEpoch& e = f.epochs[k];
        f.grids.push_back(mapper.grid(k, method));
        f.without.push_back(mapper.withoutStation(k, method));
        auto& back   = f.back.emplace_back();
        auto& global = f.global.emplace_back();
        for (const auto& p : e.points) {
            back.push_back(f.grids.back().at(p.pierce.latDeg, p.pierce.lonDeg));
            global.push_back(maps ? ionexVtec(*maps, e.time, p.pierce.latDeg, p.pierce.lonDeg) : NONE);
            ++f.nPoints;
            if (!p.used) ++f.nLeftOut;
            else backward.add(back.back() - p.vtecTecu);
        }
        const auto collect = [&](const std::string& name, const std::vector<double>& values) {
            for (std::size_t i = 0; i < values.size(); ++i)
                if (e.points[i].used) checks[name].add(values[i] - e.points[i].vtecTecu);
        };
        for (const auto m : TEC_METHODS) collect(describe(c, m), mapper.withoutStation(k, m));
        for (const double power : powers) collect(idwName(power), mapper.withoutStationIdw(k, power));
        // The same points as the methods have.
        auto compared = f.global.back();
        for (std::size_t i = 0; i < compared.size(); ++i)
            if (!std::isfinite(f.without.back()[i])) compared[i] = NONE;
        collect(GLOBAL, compared);
        if (maps)
            for (std::size_t i = 0; i < f.grids.back().latDeg.size(); ++i)
                for (std::size_t j = 0; j < f.grids.back().lonDeg.size(); ++j)
                    againstGlobal.add(f.grids.back().values[i][j].vtecTecu
                                      - ionexVtec(*maps, e.time, f.grids.back().latDeg[i], f.grids.back().lonDeg[j]));
    }
    const auto take = [&](const std::string& name) {
        const auto it = checks.find(name);
        if (it == checks.end()) return;
        const auto r = it->second.result();
        if (r.n > 0) f.checks.push_back({name, r, it->second.median()});
    };
    for (const auto m : TEC_METHODS) take(describe(c, m));
    for (const double power : powers) take(idwName(power));
    take(GLOBAL);
    f.backward      = backward.result();
    f.againstGlobal = againstGlobal.result();
    for (const auto& x : f.checks)
        LOKI_INFO("Stations left out, " + x.name + ": RMS " + fixed(x.error.rms, 2) + " TECU");
    _writeProtocol(stations, failed, f);
    _writeTables(stations, f, maps);
    _writeIonex(f);
    return f;
}

void TecMapAnalyzer::_writeProtocol(const std::vector<NamedStationTec>& stations, const std::vector<std::string>& failed,
                                    const TecMapFindings& f) const
{
    const GnssConfig&    g = m_cfg.gnss;
    const IonoMapConfig& c = m_cfg.iono.map;
    qcreport::TextReport p(m_cfg.protocolsDir / (_name() + "_protocol.txt"), "LOKI MAP OF THE IONOSPHERE FROM GNSS STATIONS");

    p.fact("Signal biases", g.ppp.osbFile);
    if (m_cfg.iono.ionexFiles.empty()) p.fact("Global maps", "none");
    for (const auto& file : m_cfg.iono.ionexFiles) p.fact("Global maps", file);
    p.fact("Stations", std::to_string(stations.size()));
    for (const auto& s : failed) p.fact("Not used", s);
    p.fact("Maps", std::to_string(f.epochs.size()) + ", " + timeText(f.epochs.front().time) + " to "
                       + timeText(f.epochs.back().time) + " GPS time");
    p.fact("Area", "latitude " + fixed(c.southDeg, 1) + " to " + fixed(c.northDeg, 1) + ", longitude " + fixed(c.westDeg, 1)
                       + " to " + fixed(c.eastDeg, 1) + " deg, step " + fixed(c.latStepDeg, 1) + " x " + fixed(c.lonStepDeg, 1)
                       + " deg");
    p.fact("Method of the maps", describe(c, tecMethodFromString(c.method)));
    p.fact("Signals in the maps", std::to_string(f.nPoints) + ", " + std::to_string(f.nLeftOut) + " of them left out as extreme");
    p.fact("Variogram", "noise " + fixed(std::sqrt(f.variogram.nugget), 2) + " TECU, changes "
                            + fixed(std::sqrt(f.variogram.sill - f.variogram.nugget), 2) + " TECU over "
                            + fixed(f.variogram.range, 0) + " km, exponential");

    p.section("ACCURACY: WHOLE STATIONS LEFT OUT");
    p.line("TEC at the signals of one station is computed from all the other stations and compared, station after station.");
    p.line("");
    const std::vector<int> w{34, 9, 9, 9, 9, 0};
    p.row(w, {"Differences [TECU]", "Count", "Mean", "RMS", "Median", "Largest"});
    const auto row = [&](const std::string& name, const TecAgreement& a, double median) {
        p.row(w, {name, std::to_string(a.n), fixed(a.mean, 2), fixed(a.rms, 2), fixed(median, 2), fixed(a.largest, 1)});
    };
    for (const auto& x : f.checks) row(x.name, x.error, x.medianTecu);
    p.line("");
    p.line("IDW takes " + std::to_string(c.idwPoints) + " nearest signals.");
    p.line("Median = half of the differences is smaller, without their sign.");

    p.section("OTHER CHECKS OF THE MAPS");
    p.row(w, {"Differences [TECU]", "Count", "Mean", "RMS", "", "Largest"});
    const auto other = [&](const std::string& name, const TecAgreement& a) {
        if (a.n > 0) p.row(w, {name, std::to_string(a.n), fixed(a.mean, 2), fixed(a.rms, 2), "", fixed(a.largest, 1)});
    };
    other("Back from the grid to the signals", f.backward);
    other("Grid minus global maps", f.againstGlobal);

    p.section("STATIONS");
    p.line("Bias of the receiver and the map without the station minus the station, with the method of the maps.");
    p.line("");
    const std::vector<int> ws{9, 9, 10, 9, 9, 9, 9, 9, 0};
    p.row(ws, {"Station", "Lat", "Lon", "Signals", "Left out", "Mean", "RMS", "GPS [ns]", "Galileo [ns]"});
    for (std::size_t s = 0; s < stations.size(); ++s) {
        TecDifferences d;
        std::size_t    n = 0, leftOut = 0;
        for (std::size_t k = 0; k < f.epochs.size(); ++k)
            for (std::size_t i = 0; i < f.epochs[k].points.size(); ++i) {
                const TecPoint& q = f.epochs[k].points[i];
                if (q.station != s) continue;
                ++n;
                if (q.used) d.add(f.without[k][i] - q.vtecTecu);
                else ++leftOut;
            }
        const auto&  t      = stations[s].tec;
        const auto   bias   = [&t](GnssSystem system) {
            for (const auto& b : t.biases)
                if (b.system == system) return b.ns;
            return NONE;
        };
        const auto r = d.result();
        p.row(ws, {stations[s].name, fixed(t.latDeg, 2), fixed(t.lonDeg, 2), std::to_string(n), std::to_string(leftOut),
                   fixed(r.mean, 2), fixed(r.rms, 2), fixed(bias(GnssSystem::GPS), 2), fixed(bias(GnssSystem::GALILEO), 2)});
    }
    p.finish();
}

void TecMapAnalyzer::_writeTables(const std::vector<NamedStationTec>& stations, const TecMapFindings& f,
                                  const IonexFile* maps) const
{
    {
        std::vector<double> mjd, lat, lon, v, sigma, global;
        for (const auto& g : f.grids)
            for (std::size_t i = 0; i < g.latDeg.size(); ++i)
                for (std::size_t j = 0; j < g.lonDeg.size(); ++j) {
                    mjd.push_back(mjdGps(g.time));
                    lat.push_back(g.latDeg[i]);
                    lon.push_back(g.lonDeg[j]);
                    v.push_back(g.values[i][j].vtecTecu);
                    sigma.push_back(g.values[i][j].sigmaTecu);
                    global.push_back(maps ? ionexVtec(*maps, g.time, g.latDeg[i], g.lonDeg[j]) : NONE);
                }
        io::CsvTable t;
        t.add("mjd_gps", mjd);
        t.add("lat_deg", lat);
        t.add("lon_deg", lon);
        t.add("vtec_tecu", v);
        t.add("sigma_tecu", sigma);
        t.add("global_tecu", global);
        t.write(_table("grid").string());
    }
    {
        std::vector<double>      mjd, lat, lon, v, used, without, back, global;
        std::vector<std::string> station, satellite;
        for (std::size_t k = 0; k < f.epochs.size(); ++k)
            for (std::size_t i = 0; i < f.epochs[k].points.size(); ++i) {
                const TecPoint& q = f.epochs[k].points[i];
                mjd.push_back(mjdGps(f.epochs[k].time));
                station.push_back(stations[q.station].name);
                satellite.push_back(q.satellite);
                lat.push_back(q.pierce.latDeg);
                lon.push_back(q.pierce.lonDeg);
                v.push_back(q.vtecTecu);
                used.push_back(q.used ? 1.0 : 0.0);
                without.push_back(f.without[k][i]);
                back.push_back(f.back[k][i]);
                global.push_back(f.global[k][i]);
            }
        io::CsvTable t;
        t.add("mjd_gps", mjd);
        t.addText("station", station);
        t.addText("satellite", satellite);
        t.add("lat_deg", lat);
        t.add("lon_deg", lon);
        t.add("vtec_tecu", v);
        t.add("used", used);
        t.add("without_station_tecu", without);
        t.add("back_tecu", back);
        t.add("global_tecu", global);
        // A table with its own rows after the long ones.
        std::vector<std::string> names;
        std::vector<double>      placeLat, placeLon;
        for (const auto& s : stations) {
            names.push_back(s.name);
            placeLat.push_back(s.tec.latDeg);
            placeLon.push_back(s.tec.lonDeg);
        }
        t.addText("name", names);
        t.add("name_lat_deg", placeLat);
        t.add("name_lon_deg", placeLon);
        t.write(_table("points").string());
    }
    std::vector<std::string> names;
    std::vector<double>      n, mean, rms, median;
    for (const auto& x : f.checks) {
        names.push_back(x.name);
        n.push_back(static_cast<double>(x.error.n));
        mean.push_back(x.error.mean);
        rms.push_back(x.error.rms);
        median.push_back(x.medianTecu);
    }
    io::CsvTable t;
    t.addText("method", names);
    t.add("count", n);
    t.add("mean_tecu", mean);
    t.add("rms_tecu", rms);
    t.add("median_tecu", median);
    t.write(_table("check").string());
    LOKI_INFO("CSV files written to " + m_cfg.csvDir.string());
}

void TecMapAnalyzer::_writeIonex(const TecMapFindings& f) const
{
    IonexFile out;
    out.mappingFunction = m_cfg.iono.mapping == "mslm" ? "MSLM" : "COSZ";
    out.mapHeight       = m_cfg.iono.shellHeightKm;
    bool sigma = false;
    for (const auto& g : f.grids) {
        TecMap map;
        map.time = g.time;
        map.lats.assign(g.latDeg.rbegin(), g.latDeg.rend());
        map.lons  = g.lonDeg;
        TecMap rms = map;
        for (auto r = g.values.rbegin(); r != g.values.rend(); ++r) {
            auto &tec = map.tec.emplace_back(), &error = rms.tec.emplace_back();
            for (const auto& v : *r) {
                // Negative TEC does not exist, interpolation can give it at night.
                tec.push_back(std::isfinite(v.vtecTecu) ? std::max(0.0, v.vtecTecu) : NONE);
                error.push_back(v.sigmaTecu);
                sigma = sigma || std::isfinite(v.sigmaTecu);
            }
        }
        out.tecMaps.push_back(std::move(map));
        out.rmsMaps.push_back(std::move(rms));
    }
    if (!sigma) out.rmsMaps.clear();
    const auto path = m_cfg.csvDir / (_name() + ".inx");
    writeIonex(out, path.string(), {"Regional maps of LOKI, method " + m_cfg.iono.map.method,
                                    "Time of the maps is GPS time"});
    LOKI_INFO("IONEX file written to " + path.string());
}

} // namespace loki::gnss
