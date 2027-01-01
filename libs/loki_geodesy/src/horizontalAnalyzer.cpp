#include <loki/geodesy/horizontalAnalyzer.hpp>

#include "networkReportTools.hpp"

#include <loki/core/logger.hpp>

#include <utility>

using namespace loki;

namespace loki::geodesy {

HorizontalAnalyzer::HorizontalAnalyzer(const NetworkAppConfig& cfg) : m_cfg(cfg) {}

HorizontalSettings HorizontalAnalyzer::_settings() const
{
    HorizontalSettings settings;
    networkreport::fillSettings(settings, m_cfg.network, m_cfg.network.horizontal);
    return settings;
}

HorizontalData HorizontalAnalyzer::planned(HorizontalData data) const
{
    data.observations = expectedHorizontal(data.points, std::move(data.observations), _settings());
    return data;
}

HorizontalEstimate HorizontalAnalyzer::estimate(const HorizontalData& data) const
{
    return adjustHorizontal(data.points, data.observations, _settings());
}

HorizontalEstimate HorizontalAnalyzer::run(const HorizontalData& input) const
{
    const bool isPlan = m_cfg.network.isPlan();
    const HorizontalData data = isPlan ? planned(input) : input;
    const HorizontalEstimate e = estimate(data);
    LOKI_INFO("HorizontalAnalyzer: " + std::to_string(e.unknowns) + " unknowns, redundancy "
              + std::to_string(e.dof) + ", " + std::to_string(e.iterations) + " iterations");
    networkreport::logVerdicts("HorizontalAnalyzer", data, e);
    // A plan must not overwrite the adjustment of the same file.
    const std::string dataset = data.observationsPath.stem().string() + (isPlan ? "_plan" : "");
    _writeProtocol(data, e, dataset);
    _writeCsv(data, e, dataset);
    return e;
}

} // namespace loki::geodesy
