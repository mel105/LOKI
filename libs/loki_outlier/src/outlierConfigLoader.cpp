#include "loki/outlier/outlierConfigLoader.hpp"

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
//  OutlierConfigLoader::load
// -----------------------------------------------------------------------------

OutlierAppConfig OutlierConfigLoader::load(const std::filesystem::path& jsonPath)
{
    OutlierAppConfig cfg;
    const json j = ConfigLoader::loadBase(jsonPath, cfg);

    cfg.outlier      = parse(j.value("outlier", json::object()));
    cfg.outlierPlots = parsePlots(j.value("plots", json::object()));

    return cfg;
}

// -----------------------------------------------------------------------------
//  OutlierConfigLoader::parse
// -----------------------------------------------------------------------------

OutlierConfig OutlierConfigLoader::parse(const nlohmann::json& j)
{
    OutlierConfig cfg;

    if (j.contains("deseasonalization")) {
        const auto& ds = j.at("deseasonalization");
        cfg.deseasonalization.strategy          = getOrDefault<std::string>(ds, "strategy",              "none", false);
        cfg.deseasonalization.maWindowSize       = getOrDefault<int>        (ds, "ma_window_size",        365,    false);
        cfg.deseasonalization.medianYearMinYears = getOrDefault<int>        (ds, "median_year_min_years", 5,      false);
    }

    if (j.contains("detection")) {
        const auto& d = j.at("detection");
        cfg.detection.method          = getOrDefault<std::string>(d, "method",           "mad", false);
        cfg.detection.iqrMultiplier   = getOrDefault<double>     (d, "iqr_multiplier",   1.5,   false);
        cfg.detection.madMultiplier   = getOrDefault<double>     (d, "mad_multiplier",   3.0,   false);
        cfg.detection.zscoreThreshold = getOrDefault<double>     (d, "zscore_threshold", 3.0,   false);
    }

    if (j.contains("replacement")) {
        const auto& r = j.at("replacement");
        cfg.replacement.strategy      = getOrDefault<std::string>(r, "strategy",        "linear", false);
        cfg.replacement.maxFillLength = getOrDefault<int>        (r, "max_fill_length", 0,        false);
    }

    if (j.contains("hat_matrix")) {
        const auto& hm = j.at("hat_matrix");
        cfg.hatMatrix.arOrder           = getOrDefault<int>   (hm, "ar_order",           5,    false);
        cfg.hatMatrix.significanceLevel = getOrDefault<double>(hm, "significance_level",  0.05, false);
        cfg.hatMatrix.enabled           = getOrDefault<bool>  (hm, "enabled",             true, false);

        if (cfg.hatMatrix.arOrder < 1) {
            throw ConfigException(
                "ConfigLoader: outlier.hat_matrix.ar_order must be >= 1, got "
                + std::to_string(cfg.hatMatrix.arOrder) + ".");
        }
        if (cfg.hatMatrix.significanceLevel <= 0.0 || cfg.hatMatrix.significanceLevel >= 1.0) {
            throw ConfigException(
                "ConfigLoader: outlier.hat_matrix.significance_level must be in (0, 1), got "
                + std::to_string(cfg.hatMatrix.significanceLevel) + ".");
        }
    }

    return cfg;
}

// -----------------------------------------------------------------------------
//  OutlierConfigLoader::parsePlots
// -----------------------------------------------------------------------------

OutlierPlotConfig OutlierConfigLoader::parsePlots(const nlohmann::json& j)
{
    OutlierPlotConfig cfg;

    if (j.contains("enabled")) {
        const auto& e = j["enabled"];
        if (e.contains("original_series"))       cfg.originalSeries      = e["original_series"].get<bool>();
        if (e.contains("adjusted_series"))       cfg.adjustedSeries      = e["adjusted_series"].get<bool>();
        if (e.contains("homog_comparison"))      cfg.homogComparison     = e["homog_comparison"].get<bool>();
        if (e.contains("deseasonalized"))        cfg.deseasonalized      = e["deseasonalized"].get<bool>();
        if (e.contains("seasonal_overlay"))      cfg.seasonalOverlay     = e["seasonal_overlay"].get<bool>();
        if (e.contains("residuals_with_bounds")) cfg.residualsWithBounds = e["residuals_with_bounds"].get<bool>();
        if (e.contains("outlier_overlay"))       cfg.outlierOverlay      = e["outlier_overlay"].get<bool>();
        if (e.contains("leverage_plot"))         cfg.leveragePlot        = e["leverage_plot"].get<bool>();
    }

    return cfg;
}

} // namespace loki
