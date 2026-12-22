#include "loki/decomposition/decompositionConfigLoader.hpp"

#include "loki/core/configLoader.hpp"
#include "loki/core/configUtils.hpp"
#include "loki/core/exceptions.hpp"
#include "loki/core/logger.hpp"

#include <nlohmann/json.hpp>

#include <filesystem>
#include <string>
#include <vector>

using namespace loki;

namespace loki {

using json = nlohmann::json;
using configutil::getOrDefault;

// -----------------------------------------------------------------------------
//  DecompositionConfigLoader::load
// -----------------------------------------------------------------------------

DecompositionAppConfig DecompositionConfigLoader::load(const std::filesystem::path& jsonPath)
{
    DecompositionAppConfig cfg;
    const json j = ConfigLoader::loadBase(jsonPath, cfg);

    cfg.decomposition      = parse(j.value("decomposition", json::object()));
    cfg.decompositionPlots = parsePlots(j.value("plots", json::object()));

    return cfg;
}

// -----------------------------------------------------------------------------
//  DecompositionConfigLoader::parse
// -----------------------------------------------------------------------------

DecompositionConfig DecompositionConfigLoader::parse(const nlohmann::json& j)
{
    DecompositionConfig cfg;

    cfg.gapFillStrategy  = getOrDefault<std::string>(j, "gap_fill_strategy",   "linear", false);
    cfg.gapFillMaxLength = getOrDefault<int>        (j, "gap_fill_max_length", 0,        false);

    const std::string method = getOrDefault<std::string>(j, "method", "classical", false);
    if      (method == "classical") cfg.method = DecompositionMethodEnum::CLASSICAL;
    else if (method == "stl")       cfg.method = DecompositionMethodEnum::STL;
    else {
        LOKI_WARNING("ConfigLoader: decomposition.method unknown value '"
                     + method + "' -- using 'classical'.");
        cfg.method = DecompositionMethodEnum::CLASSICAL;
    }

    cfg.period = getOrDefault<int>(j, "period", 1461, false);
    if (cfg.period < 2) {
        throw ConfigException(
            "ConfigLoader: decomposition.period must be >= 2, got "
            + std::to_string(cfg.period) + ".");
    }

    if (j.contains("classical")) {
        const auto& c = j.at("classical");
        cfg.classical.trendFilter  = getOrDefault<std::string>(c, "trend_filter",  "moving_average", false);
        cfg.classical.seasonalType = getOrDefault<std::string>(c, "seasonal_type", "median",         false);

        if (cfg.classical.trendFilter != "moving_average") {
            LOKI_WARNING("ConfigLoader: decomposition.classical.trend_filter '"
                         + cfg.classical.trendFilter
                         + "' not recognised -- using 'moving_average'.");
            cfg.classical.trendFilter = "moving_average";
        }
        if (cfg.classical.seasonalType != "median" && cfg.classical.seasonalType != "mean") {
            throw ConfigException(
                "ConfigLoader: decomposition.classical.seasonal_type must be "
                "'median' or 'mean', got '" + cfg.classical.seasonalType + "'.");
        }
    }

    if (j.contains("stl")) {
        const auto& s = j.at("stl");
        cfg.stl.nInner     = getOrDefault<int>   (s, "n_inner",      2,   false);
        cfg.stl.nOuter     = getOrDefault<int>   (s, "n_outer",      1,   false);
        cfg.stl.sDegree    = getOrDefault<int>   (s, "s_degree",     1,   false);
        cfg.stl.tDegree    = getOrDefault<int>   (s, "t_degree",     1,   false);
        cfg.stl.sBandwidth = getOrDefault<double>(s, "s_bandwidth",  0.0, false);
        cfg.stl.tBandwidth = getOrDefault<double>(s, "t_bandwidth",  0.0, false);

        if (cfg.stl.nInner < 1) {
            throw ConfigException(
                "ConfigLoader: decomposition.stl.n_inner must be >= 1, got "
                + std::to_string(cfg.stl.nInner) + ".");
        }
        if (cfg.stl.nOuter < 0) {
            throw ConfigException(
                "ConfigLoader: decomposition.stl.n_outer must be >= 0, got "
                + std::to_string(cfg.stl.nOuter) + ".");
        }
        if (cfg.stl.sDegree != 1 && cfg.stl.sDegree != 2) {
            throw ConfigException(
                "ConfigLoader: decomposition.stl.s_degree must be 1 or 2, got "
                + std::to_string(cfg.stl.sDegree) + ".");
        }
        if (cfg.stl.tDegree != 1 && cfg.stl.tDegree != 2) {
            throw ConfigException(
                "ConfigLoader: decomposition.stl.t_degree must be 1 or 2, got "
                + std::to_string(cfg.stl.tDegree) + ".");
        }
        if (cfg.stl.sBandwidth < 0.0 || cfg.stl.sBandwidth > 1.0) {
            throw ConfigException(
                "ConfigLoader: decomposition.stl.s_bandwidth must be in [0, 1], got "
                + std::to_string(cfg.stl.sBandwidth) + ".");
        }
        if (cfg.stl.tBandwidth < 0.0 || cfg.stl.tBandwidth > 1.0) {
            throw ConfigException(
                "ConfigLoader: decomposition.stl.t_bandwidth must be in [0, 1], got "
                + std::to_string(cfg.stl.tBandwidth) + ".");
        }
    }

    cfg.significanceLevel = getOrDefault<double>(j, "significance_level", 0.05, false);
    if (cfg.significanceLevel <= 0.0 || cfg.significanceLevel >= 1.0) {
        throw ConfigException(
            "ConfigLoader: decomposition.significance_level must be in (0, 1), got "
            + std::to_string(cfg.significanceLevel) + ".");
    }

    return cfg;
}

// -----------------------------------------------------------------------------
//  DecompositionConfigLoader::parsePlots
// -----------------------------------------------------------------------------

DecompositionPlotConfig DecompositionConfigLoader::parsePlots(const nlohmann::json& j)
{
    DecompositionPlotConfig cfg;

    if (j.contains("enabled")) {
        const auto& e = j["enabled"];
        if (e.contains("decomp_overlay"))     cfg.decompOverlay     = e["decomp_overlay"].get<bool>();
        if (e.contains("decomp_panels"))      cfg.decompPanels      = e["decomp_panels"].get<bool>();
        if (e.contains("decomp_diagnostics")) cfg.decompDiagnostics = e["decomp_diagnostics"].get<bool>();
    }

    return cfg;
}

} // namespace loki
