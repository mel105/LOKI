#include <loki/gnss/ionoAnalyzer.hpp>

#include "qcFormat.hpp"
#include "tecDifferences.hpp"

#include <loki/gnss/ionexFile.hpp>
#include <loki/gnss/signalBands.hpp>

#include <cmath>
#include <map>

using namespace loki;

namespace loki::gnss {

using qcreport::fixed;

double receiverBiasInMaps(const IonexFile* maps, GnssSystem system, const std::string& station)
{
    if (maps != nullptr)
        if (const auto it = maps->stationBiasNs.find(systemLetter(system) + station.substr(0, 4)); it != maps->stationBiasNs.end())
            return it->second;
    return std::numeric_limits<double>::quiet_NaN();
}

std::map<GnssSystem, double> knownReceiverBiases(const IonoConfig& cfg, const IonexFile* maps, const std::string& station)
{
    std::map<GnssSystem, double> known;
    if (cfg.receiverBias != "maps") return known;
    for (const GnssSystem system : {GnssSystem::GPS, GnssSystem::GALILEO}) {
        if (const double ns = receiverBiasInMaps(maps, system, station); std::isfinite(ns)) known[system] = ns;
        else LOKI_WARNING("The maps have no bias of " + station + " for " + systemConfigName(system) + ", it is estimated.");
    }
    return known;
}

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
    const auto        known = knownReceiverBiases(m_cfg.iono, in.maps, g.station);
    LOKI_INFO("Computing TEC of satellites over " + fixed(g.elevationMaskDeg, 0) + " deg...");
    f.tec = StationTec(m_cfg.iono, g.constellations, g.elevationMaskDeg).compute(*in.obs, *in.nav, *in.osb, known);
    const StationTecResult& t = f.tec;
    LOKI_INFO(std::to_string(t.arcs.size()) + " parts of satellites without an interruption, residuals "
              + fixed(t.residualTecu, 2) + " TECU");

    const auto  mapAt = [&](const GpsTime& time, double lat, double lon) {
        return in.maps ? ionexVtec(*in.maps, time, lat, lon) : NONE;
    };
    TecDifferences zenith, samples;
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
    for (const auto& b : t.biases) f.biasMapNs.push_back(receiverBiasInMaps(in.maps, b.system, g.station));
    if (f.zenith.n > 0)
        LOKI_INFO("VTEC over the station minus maps: mean " + fixed(f.zenith.mean, 2) + ", RMS "
                  + fixed(f.zenith.rms, 2) + " TECU");
    _writeProtocol(in, f);
    _writeTables(f);
    return f;
}

} // namespace loki::gnss
