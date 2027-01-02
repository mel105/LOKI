#include <loki/gnss/ionoAnalyzer.hpp>

#include "qcFormat.hpp"

#include <loki/gnss/ionexFile.hpp>
#include <loki/gnss/signalBands.hpp>

#include <cmath>
#include <map>

using namespace loki;

namespace loki::gnss {

using qcreport::fixed;

namespace {

/// Collects differences one by one.
class Differences {
public:
    void add(double d)
    {
        if (!std::isfinite(d)) return;
        ++m_out.n;
        m_sum += d;
        m_squares += d * d;
        if (m_out.n == 1 || std::abs(d) > std::abs(m_out.largest)) m_out.largest = d;
    }
    [[nodiscard]] TecAgreement result() const
    {
        TecAgreement a = m_out;
        if (a.n == 0) return a;
        a.mean = m_sum / static_cast<double>(a.n);
        a.rms  = std::sqrt(m_squares / static_cast<double>(a.n));
        return a;
    }

private:
    TecAgreement m_out;
    double       m_sum{0.0}, m_squares{0.0};
};

} // namespace

IonoAnalyzer::IonoAnalyzer(const IonoAppConfig& cfg) : m_cfg(cfg) {}

std::filesystem::path IonoAnalyzer::_table(const std::string& name) const
{
    return m_cfg.csvDir / ("iono_" + m_cfg.gnss.station + "_" + name + ".csv");
}

IonoFindings IonoAnalyzer::run(const IonoInputs& in) const
{
    constexpr double NONE = std::numeric_limits<double>::quiet_NaN();
    const GnssConfig& g   = m_cfg.gnss;
    IonoFindings      f;
    const auto        biasInMaps = [&](GnssSystem system) {
        if (!in.maps) return NONE;
        const auto it = in.maps->stationBiasNs.find(systemLetter(system) + g.station.substr(0, 4));
        return it != in.maps->stationBiasNs.end() ? it->second : NONE;
    };
    std::map<GnssSystem, double> known;
    if (m_cfg.iono.receiverBias == "maps")
        for (const GnssSystem system : {GnssSystem::GPS, GnssSystem::GALILEO}) {
            if (const double ns = biasInMaps(system); std::isfinite(ns)) known[system] = ns;
            else LOKI_WARNING("The maps have no bias of " + g.station + " for " + systemConfigName(system)
                              + ", it is estimated.");
        }
    LOKI_INFO("Computing TEC of satellites over " + fixed(g.elevationMaskDeg, 0) + " deg...");
    f.tec = StationTec(m_cfg.iono, g.constellations, g.elevationMaskDeg).compute(*in.obs, *in.nav, *in.osb, known);
    const StationTecResult& t = f.tec;
    LOKI_INFO(std::to_string(t.arcs.size()) + " parts of satellites without an interruption, residuals "
              + fixed(t.residualTecu, 2) + " TECU");

    const auto  mapAt = [&](const GpsTime& time, double lat, double lon) {
        return in.maps ? ionexVtec(*in.maps, time, lat, lon) : NONE;
    };
    Differences zenith, samples;
    for (const auto& z : t.zenith) {
        f.zenithMapTecu.push_back(mapAt(z.time, t.geocentricLatDeg, t.lonDeg));
        zenith.add(z.vtecTecu - f.zenithMapTecu.back());
    }
    for (const auto& a : t.arcs) {
        auto& list = f.samplesMapTecu.emplace_back();
        for (const auto& s : a.samples) {
            list.push_back(mapAt(s.time, s.pierce.latDeg, s.pierce.lonDeg));
            samples.add(s.vtecTecu - list.back());
            if (!std::isfinite(s.roti)) continue;
            ++f.nRoti;
            if (s.roti > m_cfg.iono.rotiLimit) ++f.nDisturbed;
        }
    }
    f.zenith  = zenith.result();
    f.samples = samples.result();
    for (const auto& b : t.biases) f.biasMapNs.push_back(biasInMaps(b.system));
    if (f.zenith.n > 0)
        LOKI_INFO("VTEC over the station minus maps: mean " + fixed(f.zenith.mean, 2) + ", RMS "
                  + fixed(f.zenith.rms, 2) + " TECU");
    _writeProtocol(in, f);
    _writeTables(f);
    return f;
}

} // namespace loki::gnss
