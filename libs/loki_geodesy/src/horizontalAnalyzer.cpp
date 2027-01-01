#include <loki/geodesy/horizontalAnalyzer.hpp>

#include "networkReportTools.hpp"

#include <loki/core/logger.hpp>

using namespace loki;

namespace loki::geodesy {

HorizontalAnalyzer::HorizontalAnalyzer(const NetworkAppConfig& cfg) : m_cfg(cfg) {}

HorizontalEstimate HorizontalAnalyzer::estimate(const HorizontalData& data) const
{
    HorizontalSettings settings;
    networkreport::fillSettings(settings, m_cfg.network, m_cfg.network.horizontal);
    return adjustHorizontal(data.points, data.observations, settings);
}

HorizontalEstimate HorizontalAnalyzer::run(const HorizontalData& data) const
{
    HorizontalEstimate e = estimate(data);
    LOKI_INFO("HorizontalAnalyzer: " + std::to_string(e.unknowns) + " unknowns, redundancy "
              + std::to_string(e.dof) + ", " + std::to_string(e.iterations) + " iterations");
    networkreport::logVerdicts("HorizontalAnalyzer", data, e);
    const std::string dataset = data.observationsPath.stem().string();
    _writeProtocol(data, e, dataset);
    _writeCsv(data, e, dataset);
    return e;
}

} // namespace loki::geodesy
