#include <loki/geodesy/horizontalAnalyzer.hpp>

#include <loki/core/logger.hpp>

using namespace loki;

namespace loki::geodesy {

HorizontalAnalyzer::HorizontalAnalyzer(const NetworkAppConfig& cfg) : m_cfg(cfg) {}

HorizontalEstimate HorizontalAnalyzer::estimate(const HorizontalData& data) const
{
    const NetworkConfig& c = m_cfg.network;
    HorizontalSettings   settings;
    settings.free           = c.horizontal.datum == "free";
    settings.estimateScale  = c.horizontal.estimateScale;
    settings.scaleBySigma0  = c.variance == "a_posteriori";
    settings.removeOutliers = c.outliers == "remove";
    settings.significance   = c.significance;
    settings.power          = c.horizontal.power;
    return adjustHorizontal(data.points, data.observations, settings);
}

HorizontalEstimate HorizontalAnalyzer::run(const HorizontalData& data) const
{
    HorizontalEstimate e = estimate(data);
    LOKI_INFO("HorizontalAnalyzer: " + std::to_string(e.unknowns) + " unknowns, redundancy "
              + std::to_string(e.dof) + ", " + std::to_string(e.iterations) + " iterations");
    for (const std::string& id : data.unused) {
        LOKI_WARNING("HorizontalAnalyzer: point '" + id + "' has no measurement and is not used.");
    }
    const auto report = [](const PlanResidual& r, const std::string& name) {
        if (!r.used) LOKI_WARNING("HorizontalAnalyzer: " + name + " was left out as an outlier.");
        else if (r.suspicious) LOKI_WARNING("HorizontalAnalyzer: " + name + " may have a gross error"
            + (r.group > 0 ? ", or another one of group " + std::to_string(r.group) : "") + ".");
    };
    for (std::size_t i = 0; i < data.observations.size(); ++i) {
        const PlanObservation& o = data.observations[i];
        report(e.observations[i], "measurement " + std::to_string(i + 1) + " ("
               + data.points[o.station].id + " - " + data.points[o.target].id + ")");
    }
    for (std::size_t p = 0; p < data.points.size(); ++p) {
        if (e.known[p]) report(*e.known[p], "position of '" + data.points[p].id + "'");
    }
    const std::string dataset = data.observationsPath.stem().string();
    _writeProtocol(data, e, dataset);
    _writeCsv(data, e, dataset);
    return e;
}

} // namespace loki::geodesy
