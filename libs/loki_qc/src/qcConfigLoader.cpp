#include "loki/qc/qcConfigLoader.hpp"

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
//  QcConfigLoader::load
// -----------------------------------------------------------------------------

QcAppConfig QcConfigLoader::load(const std::filesystem::path& jsonPath)
{
    QcAppConfig cfg;
    const json j = ConfigLoader::loadBase(jsonPath, cfg);

    cfg.qc      = parse(j.value("qc", json::object()));
    cfg.qcPlots = parsePlots(j.value("plots", json::object()));

    return cfg;
}

// -----------------------------------------------------------------------------
//  QcConfigLoader::parse
// -----------------------------------------------------------------------------

QcConfig QcConfigLoader::parse(const nlohmann::json& j)
{
    QcConfig cfg;

    cfg.temporalEnabled     = getOrDefault<bool>  (j, "temporal_enabled",     true,  false);
    cfg.statsEnabled        = getOrDefault<bool>  (j, "stats_enabled",        true,  false);
    cfg.outlierEnabled      = getOrDefault<bool>  (j, "outlier_enabled",      true,  false);
    cfg.samplingEnabled     = getOrDefault<bool>  (j, "sampling_enabled",     true,  false);
    cfg.seasonalEnabled     = getOrDefault<bool>  (j, "seasonal_enabled",     true,  false);
    cfg.hurstEnabled        = getOrDefault<bool>  (j, "hurst_enabled",        true,  false);
    cfg.maWindowSize        = getOrDefault<int>   (j, "ma_window_size",       365,   false);
    cfg.significanceLevel   = getOrDefault<double>(j, "significance_level",   0.05,  false);
    cfg.uniformityThreshold = getOrDefault<double>(j, "uniformity_threshold", 0.05,  false);
    cfg.minSpanYears        = getOrDefault<double>(j, "min_span_years",       10.0,  false);

    if (cfg.maWindowSize < 3) {
        throw ConfigException(
            "ConfigLoader: qc.ma_window_size must be >= 3, got "
            + std::to_string(cfg.maWindowSize) + ".");
    }
    if (cfg.significanceLevel <= 0.0 || cfg.significanceLevel >= 1.0) {
        throw ConfigException(
            "ConfigLoader: qc.significance_level must be in (0, 1), got "
            + std::to_string(cfg.significanceLevel) + ".");
    }
    if (cfg.uniformityThreshold < 0.0 || cfg.uniformityThreshold > 1.0) {
        throw ConfigException(
            "ConfigLoader: qc.uniformity_threshold must be in [0, 1], got "
            + std::to_string(cfg.uniformityThreshold) + ".");
    }
    if (cfg.minSpanYears <= 0.0) {
        throw ConfigException(
            "ConfigLoader: qc.min_span_years must be > 0, got "
            + std::to_string(cfg.minSpanYears) + ".");
    }

    // ---- outlier sub-section ------------------------------------------------
    if (j.contains("outlier")) {
        const auto& o = j.at("outlier");

        cfg.outlier.iqrEnabled      = getOrDefault<bool>  (o, "iqr_enabled",      true,  false);
        cfg.outlier.iqrMultiplier   = getOrDefault<double>(o, "iqr_multiplier",   1.5,   false);
        cfg.outlier.madEnabled      = getOrDefault<bool>  (o, "mad_enabled",      true,  false);
        cfg.outlier.madMultiplier   = getOrDefault<double>(o, "mad_multiplier",   3.0,   false);
        cfg.outlier.zscoreEnabled   = getOrDefault<bool>  (o, "zscore_enabled",   true,  false);
        cfg.outlier.zscoreThreshold = getOrDefault<double>(o, "zscore_threshold", 3.0,   false);

        if (cfg.outlier.iqrMultiplier <= 0.0) {
            throw ConfigException(
                "ConfigLoader: qc.outlier.iqr_multiplier must be > 0, got "
                + std::to_string(cfg.outlier.iqrMultiplier) + ".");
        }
        if (cfg.outlier.madMultiplier <= 0.0) {
            throw ConfigException(
                "ConfigLoader: qc.outlier.mad_multiplier must be > 0, got "
                + std::to_string(cfg.outlier.madMultiplier) + ".");
        }
        if (cfg.outlier.zscoreThreshold <= 0.0) {
            throw ConfigException(
                "ConfigLoader: qc.outlier.zscore_threshold must be > 0, got "
                + std::to_string(cfg.outlier.zscoreThreshold) + ".");
        }
    }

    // ---- seasonal sub-section -----------------------------------------------
    if (j.contains("seasonal")) {
        const auto& s = j.at("seasonal");

        cfg.seasonal.enabled          = getOrDefault<bool>  (s, "enabled",            true, false);
        cfg.seasonal.minYearsPerSlot  = getOrDefault<int>   (s, "min_years_per_slot",  5,   false);
        cfg.seasonal.minMonthCoverage = getOrDefault<double>(s, "min_month_coverage",  0.5, false);

        if (cfg.seasonal.minYearsPerSlot < 1) {
            throw ConfigException(
                "ConfigLoader: qc.seasonal.min_years_per_slot must be >= 1, got "
                + std::to_string(cfg.seasonal.minYearsPerSlot) + ".");
        }
        if (cfg.seasonal.minMonthCoverage < 0.0 || cfg.seasonal.minMonthCoverage > 1.0) {
            throw ConfigException(
                "ConfigLoader: qc.seasonal.min_month_coverage must be in [0, 1], got "
                + std::to_string(cfg.seasonal.minMonthCoverage) + ".");
        }
    }

    return cfg;
}

// -----------------------------------------------------------------------------
//  QcConfigLoader::parsePlots
// -----------------------------------------------------------------------------

QcPlotConfig QcConfigLoader::parsePlots(const nlohmann::json& j)
{
    QcPlotConfig cfg;

    if (j.contains("qc_coverage"))  cfg.qcCoverage  = j["qc_coverage"].get<bool>();
    if (j.contains("qc_histogram")) cfg.qcHistogram = j["qc_histogram"].get<bool>();
    if (j.contains("qc_acf"))       cfg.qcAcf       = j["qc_acf"].get<bool>();

    return cfg;
}

} // namespace loki
