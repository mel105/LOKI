#include "loki/homogeneity/homogeneityConfigLoader.hpp"

#include "loki/core/configLoader.hpp"
#include "loki/core/configUtils.hpp"
#include "loki/core/duration.hpp"
#include "loki/outlier/outlierConfigLoader.hpp"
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
//  HomogeneityConfigLoader::load
// -----------------------------------------------------------------------------

HomogeneityAppConfig HomogeneityConfigLoader::load(const std::filesystem::path& jsonPath)
{
    HomogeneityAppConfig cfg;
    const json j = ConfigLoader::loadBase(jsonPath, cfg);

    // PlotOutlier (used by PlotHomogeneity) reads the outlier sections.
    cfg.outlier          = OutlierConfigLoader::parse     (j.value("outlier",     json::object()));
    cfg.outlierPlots     = OutlierConfigLoader::parsePlots(j.value("plots",       json::object()));
    cfg.homogeneity      = parse                          (j.value("homogeneity", json::object()));
    cfg.homogeneityPlots = parsePlots                     (j.value("plots",       json::object()));

    return cfg;
}

// -----------------------------------------------------------------------------
//  OutlierFilter
// -----------------------------------------------------------------------------

namespace {

/// Parses a pre/post outlier block of the "homogeneity" section.
OutlierFilterConfig parseOutlierFilter(const nlohmann::json& j, double defaultMadMultiplier)
{
    OutlierFilterConfig cfg;
    cfg.enabled             = getOrDefault<bool>       (j, "enabled",              false,                false);
    cfg.method              = getOrDefault<std::string>(j, "method",               "mad_bounds",         false);
    cfg.madMultiplier       = getOrDefault<double>     (j, "mad_multiplier",       defaultMadMultiplier, false);
    cfg.iqrMultiplier       = getOrDefault<double>     (j, "iqr_multiplier",       1.5,                  false);
    cfg.zscoreThreshold     = getOrDefault<double>     (j, "zscore_threshold",     3.0,                  false);
    cfg.replacementStrategy = getOrDefault<std::string>(j, "replacement_strategy", "linear",             false);
    cfg.maxFillLength       = getOrDefault<int>        (j, "max_fill_length",      0,                    false);
    return cfg;
}

} // anonymous namespace

// -----------------------------------------------------------------------------
//  HomogeneityConfigLoader::parse
// -----------------------------------------------------------------------------

HomogeneityConfig HomogeneityConfigLoader::parse(const nlohmann::json& j)
{
    HomogeneityConfig cfg;

    cfg.applyGapFilling  = getOrDefault<bool>(j, "apply_gap_filling",  true,  false);
    cfg.applyAdjustment  = getOrDefault<bool>(j, "apply_adjustment",   true,  false);
    cfg.adjustmentReference = getOrDefault<std::string>(j, "adjustment_reference", "last", false);
    if (cfg.adjustmentReference != "first" && cfg.adjustmentReference != "last") {
        throw ConfigException("homogeneity.adjustment_reference must be 'first' or 'last', got '"
                              + cfg.adjustmentReference + "'.");
    }

    if (j.contains("gap_filling")) {
        const auto& gf = j.at("gap_filling");
        cfg.gapFilling.strategy           = getOrDefault<std::string>(gf, "strategy",             "linear", false);
        cfg.gapFilling.maxFillLength      = getOrDefault<int>        (gf, "max_fill_length",      0,        false);
        cfg.gapFilling.gapThresholdFactor = getOrDefault<double>     (gf, "gap_threshold_factor", 1.5,      false);
        cfg.gapFilling.minSeriesYears     = getOrDefault<int>        (gf, "min_series_years",     10,       false);
    }

    if (j.contains("pre_outlier"))
        cfg.preOutlier = parseOutlierFilter(j.at("pre_outlier"), 5.0);

    if (j.contains("deseasonalization")) {
        const auto& ds = j.at("deseasonalization");
        cfg.deseasonalization.strategy           = getOrDefault<std::string>(ds, "strategy",              "median_year", false);
        cfg.deseasonalization.maWindowSize        = getOrDefault<int>        (ds, "ma_window_size",        365,           false);
        cfg.deseasonalization.medianYearMinYears  = getOrDefault<int>        (ds, "median_year_min_years", 5,             false);
    }

    if (j.contains("post_outlier"))
        cfg.postOutlier = parseOutlierFilter(j.at("post_outlier"), 3.0);

    if (j.contains("detection")) {
        const auto& d = j.at("detection");
        cfg.detection.method               = getOrDefault<std::string>(d, "method",                 "yao_davis", false);
        cfg.detection.significanceLevel    = getOrDefault<double>     (d, "significance_level",     0.05,  false);
        cfg.detection.acfDependenceLimit   = getOrDefault<double>     (d, "acf_dependence_limit",   0.2,   false);
        cfg.detection.correctForDependence = getOrDefault<bool>       (d, "correct_for_dependence", true,  false);
        cfg.detection.minSegmentPoints     = getOrDefault<int>        (d, "min_segment_points",     60,    false);
        cfg.detection.minSegmentSeconds    = getOrDefault<double>     (d, "min_segment_seconds",    0.0,   false);
        cfg.detection.minSegmentDuration   = getOrDefault<std::string>(d, "min_segment_duration",   "",    false);
        if (!cfg.detection.minSegmentDuration.empty()) {
            // Human-readable duration overrides min_segment_seconds.
            cfg.detection.minSegmentSeconds = parseDurationSeconds(cfg.detection.minSegmentDuration);
        }
        if (cfg.detection.minSegmentSeconds < 0.0) {
            throw ConfigException("homogeneity.detection.min_segment_seconds must be >= 0.");
        }
        if (d.contains("snht")) {
            const auto& sn = d.at("snht");
            cfg.detection.snht.nPermutations = getOrDefault<int>     (sn, "n_permutations", 999, false);
            cfg.detection.snht.seed          = getOrDefault<uint64_t>(sn, "seed",           0,   false);
        }
        if (d.contains("pelt")) {
            const auto& p = d.at("pelt");
            cfg.detection.pelt.penaltyType     = getOrDefault<std::string>(p, "penalty_type",      "bic", false);
            cfg.detection.pelt.fixedPenalty    = getOrDefault<double>     (p, "fixed_penalty",     0.0,   false);
            cfg.detection.pelt.minSegmentLength = getOrDefault<int>       (p, "min_segment_length", 2,    false);
        }
        if (d.contains("bocpd")) {
            const auto& b = d.at("bocpd");
            cfg.detection.bocpd.hazardLambda     = getOrDefault<double>(b, "hazard_lambda",      250.0, false);
            cfg.detection.bocpd.priorMean        = getOrDefault<double>(b, "prior_mean",          0.0,  false);
            cfg.detection.bocpd.priorVar         = getOrDefault<double>(b, "prior_var",           1.0,  false);
            cfg.detection.bocpd.priorAlpha       = getOrDefault<double>(b, "prior_alpha",         1.0,  false);
            cfg.detection.bocpd.priorBeta        = getOrDefault<double>(b, "prior_beta",          1.0,  false);
            cfg.detection.bocpd.threshold        = getOrDefault<double>(b, "threshold",           0.5,  false);
            cfg.detection.bocpd.minSegmentLength = getOrDefault<int>   (b, "min_segment_length",  30,   false);
        }
    }

    return cfg;
}

// -----------------------------------------------------------------------------
//  HomogeneityConfigLoader::parsePlots
// -----------------------------------------------------------------------------

HomogeneityPlotConfig HomogeneityConfigLoader::parsePlots(const nlohmann::json& j)
{
    HomogeneityPlotConfig cfg;

    if (j.contains("enabled")) {
        const auto& e = j["enabled"];
        if (e.contains("change_points"))    cfg.changePoints    = e["change_points"].get<bool>();
        if (e.contains("shift_magnitudes")) cfg.shiftMagnitudes = e["shift_magnitudes"].get<bool>();
        if (e.contains("correction_curve")) cfg.correctionCurve = e["correction_curve"].get<bool>();
    }

    return cfg;
}

} // namespace loki
