#include <loki/geodesy/spatialAnalyzer.hpp>

#include "networkReportTools.hpp"

#include <loki/core/logger.hpp>

using namespace loki;

namespace loki::geodesy {

SpatialAnalyzer::SpatialAnalyzer(const NetworkAppConfig& cfg) : m_cfg(cfg) {}

SpatialEstimate SpatialAnalyzer::estimate(const SpatialData& data) const
{
    SpatialSettings settings;
    networkreport::fillSettings(settings, m_cfg.network, m_cfg.network.spatial);
    settings.refraction         = m_cfg.network.spatial.refraction;
    settings.estimateRefraction = m_cfg.network.spatial.estimateRefraction;
    settings.geoidHeight        = data.frame.geoidHeight();
    return adjustSpatial(data.points, data.observations, settings);
}

SpatialEstimate SpatialAnalyzer::run(const SpatialData& data) const
{
    SpatialEstimate e = estimate(data);
    LOKI_INFO("SpatialAnalyzer: " + std::to_string(e.unknowns) + " unknowns, redundancy "
              + std::to_string(e.dof) + ", " + std::to_string(e.iterations) + " iterations");
    networkreport::logVerdicts("SpatialAnalyzer", data, e);
    const std::string dataset = data.observationsPath.stem().string();
    _writeProtocol(data, e, dataset);
    _writeCsv(data, e, dataset);
    return e;
}

} // namespace loki::geodesy
