#include <loki/geodesy/plateAnalyzer.hpp>

#include <loki/core/logger.hpp>

#include <algorithm>
#include <string>

using namespace loki;

namespace loki::geodesy {

PlateAnalyzer::PlateAnalyzer(const DeformationAppConfig& cfg) : m_cfg(cfg) {}

PlateMotion PlateAnalyzer::estimate(const PlateData& data) const
{
    const PlateConfig& c = m_cfg.deformation.plate;
    PlateSettings      settings;
    settings.originRate     = c.originRate;
    settings.scaleBySigma0  = c.variance == "a_posteriori";
    settings.removeOutliers = c.outliers == "remove";
    settings.significance   = m_cfg.deformation.significance;
    return estimatePlateMotion(data.stations, data.plates, settings);
}

PlateMotion PlateAnalyzer::run(const PlateData& data) const
{
    PlateMotion m         = estimate(data);
    const auto  different = std::count_if(m.stations.begin(), m.stations.end(), [](const PlateVelocity& v) {
        return v.fit == PlateFit::DIFFERENT || v.fit == PlateFit::REMOVED;
    });
    LOKI_INFO("PlateAnalyzer: " + std::to_string(m.plates.size()) + " plates, " + std::to_string(different)
              + " of " + std::to_string(data.stations.size()) + " stations move differently");
    if (m.dof == 0) {
        LOKI_WARNING("PlateAnalyzer: there is no redundancy, nothing checks the velocities.");
    }
    _writeProtocol(data, m);
    _writeCsv(data, m);
    return m;
}

} // namespace loki::geodesy
