#include <loki/geodesy/spatialAnalyzer.hpp>

#include "networkReportTools.hpp"

#include <loki/core/logger.hpp>

#include <utility>

using namespace loki;

namespace loki::geodesy {

SpatialAnalyzer::SpatialAnalyzer(const NetworkAppConfig& cfg) : m_cfg(cfg) {}

SpatialSettings SpatialAnalyzer::_settings(const SpatialData& data) const
{
    SpatialSettings settings;
    networkreport::fillSettings(settings, m_cfg.network, m_cfg.network.spatial);
    settings.refraction         = m_cfg.network.spatial.refraction;
    settings.estimateRefraction = m_cfg.network.spatial.estimateRefraction;
    settings.geoidHeight        = data.frame.geoidHeight();
    return settings;
}

SpatialData SpatialAnalyzer::planned(SpatialData data) const
{
    data.observations = expectedSpatial(data.points, std::move(data.observations), _settings(data));
    return data;
}

SpatialEstimate SpatialAnalyzer::estimate(const SpatialData& data) const
{
    return adjustSpatial(data.points, data.observations, _settings(data));
}

SpatialEstimate SpatialAnalyzer::run(const SpatialData& input) const
{
    const bool isPlan = m_cfg.network.isPlan();
    const SpatialData data = isPlan ? planned(input) : input;
    const SpatialEstimate e = estimate(data);
    LOKI_INFO("SpatialAnalyzer: " + std::to_string(e.unknowns) + " unknowns, redundancy "
              + std::to_string(e.dof) + ", " + std::to_string(e.iterations) + " iterations");
    networkreport::logVerdicts("SpatialAnalyzer", data, e);
    // A plan must not overwrite the adjustment of the same file.
    const std::string dataset = data.observationsPath.stem().string() + (isPlan ? "_plan" : "");
    _writeProtocol(data, e, dataset);
    _writeCsv(data, e, dataset);
    return e;
}

} // namespace loki::geodesy
