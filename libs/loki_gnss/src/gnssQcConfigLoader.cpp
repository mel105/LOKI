#include <loki/gnss/gnssQcConfigLoader.hpp>

#include <loki/core/configLoader.hpp>
#include <loki/core/exceptions.hpp>
#include <loki/gnss/gnssConfigLoader.hpp>

#include <string>

using namespace loki;

namespace loki {

namespace {

/// Reads { "warning": x, "bad": y }; lowerIsWorse says on which side the bad values are.
void readLimit(const nlohmann::json& limits, const char* key, bool lowerIsWorse, GnssQcLimit& limit)
{
    const nlohmann::json j = limits.value(key, nlohmann::json::object());
    limit.warning = j.value("warning", limit.warning);
    limit.bad     = j.value("bad", limit.bad);
    const bool ordered = lowerIsWorse ? limit.bad <= limit.warning : limit.bad >= limit.warning;
    if (!ordered || limit.warning < 0.0 || limit.bad < 0.0)
        throw ConfigException(std::string("ConfigLoader: gnss_qc.limits.") + key + ": bad must be "
                              + (lowerIsWorse ? "<=" : ">=") + " warning, both >= 0.");
}

} // namespace

GnssQcAppConfig GnssQcConfigLoader::load(const std::filesystem::path& jsonPath)
{
    GnssQcAppConfig      cfg;
    const nlohmann::json j = ConfigLoader::loadBase(jsonPath, cfg);
    cfg.gnss   = GnssConfigLoader::parse(j.value("gnss", nlohmann::json::object()), cfg.workspace);
    cfg.gnssQc = parse(j.value("gnss_qc", nlohmann::json::object()));
    // Only the OBS and NAV files are read; the processing tasks belong to loki_gnss.
    cfg.gnss.task        = "parse";
    cfg.gnss.spp.enabled = false;
    cfg.gnss.ppp.enabled = false;
    return cfg;
}

GnssQcConfig GnssQcConfigLoader::parse(const nlohmann::json& j)
{
    GnssQcConfig cfg;
    cfg.minArcMinutes = j.value("min_arc_minutes", cfg.minArcMinutes);
    if (cfg.minArcMinutes <= 0.0)
        throw ConfigException("ConfigLoader: gnss_qc.min_arc_minutes must be > 0.");

    const nlohmann::json slips = j.value("slips", nlohmann::json::object());
    cfg.slips.geometryFreeM    = slips.value("geometry_free_m", cfg.slips.geometryFreeM);
    cfg.slips.wideLaneCycles   = slips.value("wide_lane_cycles", cfg.slips.wideLaneCycles);
    if (cfg.slips.geometryFreeM <= 0.0 || cfg.slips.wideLaneCycles <= 0.0)
        throw ConfigException("ConfigLoader: gnss_qc.slips: the limits must be > 0.");

    const nlohmann::json limits = j.value("limits", nlohmann::json::object());
    readLimit(limits, "epochs_percent", true, cfg.limits.epochsPercent);
    readLimit(limits, "observations_percent", true, cfg.limits.observationsPercent);
    readLimit(limits, "slips_per_1000", false, cfg.limits.slipsPer1000);
    readLimit(limits, "multipath_m", false, cfg.limits.multipathM);
    readLimit(limits, "signal_dbhz", true, cfg.limits.signalDbHz);
    readLimit(limits, "header_position_m", false, cfg.limits.headerPositionM);
    return cfg;
}

} // namespace loki
