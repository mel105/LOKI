#include "loki/filter/filterConfigLoader.hpp"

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
//  FilterConfigLoader::load
// -----------------------------------------------------------------------------

FilterAppConfig FilterConfigLoader::load(const std::filesystem::path& jsonPath)
{
    FilterAppConfig cfg;
    const json j = ConfigLoader::loadBase(jsonPath, cfg);

    cfg.filter      = parse(j.value("filter", json::object()));
    cfg.filterPlots = parsePlots(j.value("plots", json::object()));

    return cfg;
}

// -----------------------------------------------------------------------------
//  FilterConfigLoader::parse
// -----------------------------------------------------------------------------

FilterConfig FilterConfigLoader::parse(const nlohmann::json& j)
{
    FilterConfig cfg;

    if (j.contains("gap_filling")) {
        const auto& gf = j.at("gap_filling");
        cfg.gapFilling.strategy      = getOrDefault<std::string>(gf, "strategy",        "linear", false);
        cfg.gapFilling.maxFillLength = getOrDefault<int>        (gf, "max_fill_length", 0,        false);
    }

    const std::string method = getOrDefault<std::string>(j, "method", "kernel", false);
    if      (method == "moving_average")  cfg.method = FilterMethodEnum::MOVING_AVERAGE;
    else if (method == "ema")             cfg.method = FilterMethodEnum::EMA;
    else if (method == "weighted_ma")     cfg.method = FilterMethodEnum::WEIGHTED_MA;
    else if (method == "kernel")          cfg.method = FilterMethodEnum::KERNEL;
    else if (method == "loess")           cfg.method = FilterMethodEnum::LOESS;
    else if (method == "savitzky_golay")  cfg.method = FilterMethodEnum::SAVITZKY_GOLAY;
    else if (method == "spline")          cfg.method = FilterMethodEnum::SPLINE;
    else {
        LOKI_WARNING("Config 'filter.method' unknown value '" + method + "' -- using 'kernel'.");
        cfg.method = FilterMethodEnum::KERNEL;
    }

    cfg.autoWindowMethod = getOrDefault<std::string>(j, "auto_window_method", "silverman_mad", false);

    if (j.contains("moving_average")) {
        const auto& ma = j.at("moving_average");
        cfg.movingAverage.window = getOrDefault<int>(ma, "window", 365, false);
    }

    if (j.contains("ema")) {
        const auto& ema = j.at("ema");
        cfg.ema.alpha = getOrDefault<double>(ema, "alpha", 0.1, false);
        if (cfg.ema.alpha <= 0.0 || cfg.ema.alpha > 1.0) {
            throw ConfigException(
                "ConfigLoader: filter.ema.alpha must be in (0, 1], got "
                + std::to_string(cfg.ema.alpha) + ".");
        }
    }

    if (j.contains("weighted_ma")) {
        const auto& wma = j.at("weighted_ma");
        if (wma.contains("weights")) {
            cfg.weightedMa.weights = wma.at("weights").get<std::vector<double>>();
            if (cfg.weightedMa.weights.empty()) {
                throw ConfigException(
                    "ConfigLoader: filter.weighted_ma.weights must not be empty.");
            }
        }
    }

    if (j.contains("kernel")) {
        const auto& k = j.at("kernel");
        cfg.kernel.bandwidth      = getOrDefault<double>     (k, "bandwidth",       0.1,            false);
        cfg.kernel.kernelType     = getOrDefault<std::string>(k, "kernel_type",     "epanechnikov", false);
        cfg.kernel.gaussianCutoff = getOrDefault<double>     (k, "gaussian_cutoff", 3.0,            false);
    }

    if (j.contains("loess")) {
        const auto& lo = j.at("loess");
        cfg.loess.bandwidth        = getOrDefault<double>     (lo, "bandwidth",         0.25,      false);
        cfg.loess.degree           = getOrDefault<int>        (lo, "degree",            1,         false);
        cfg.loess.kernelType       = getOrDefault<std::string>(lo, "kernel_type",       "tricube", false);
        cfg.loess.robust           = getOrDefault<bool>       (lo, "robust",            false,     false);
        cfg.loess.robustIterations = getOrDefault<int>        (lo, "robust_iterations", 3,         false);
        if (cfg.loess.degree != 1 && cfg.loess.degree != 2) {
            throw ConfigException(
                "ConfigLoader: filter.loess.degree must be 1 or 2, got "
                + std::to_string(cfg.loess.degree) + ".");
        }
    }

    if (j.contains("savitzky_golay")) {
        const auto& sg = j.at("savitzky_golay");
        cfg.savitzkyGolay.window = getOrDefault<int>(sg, "window", 11, false);
        cfg.savitzkyGolay.degree = getOrDefault<int>(sg, "degree",  2, false);
    }

    if (j.contains("spline")) {
        const auto& sp = j.at("spline");
        cfg.spline.subsampleStep = getOrDefault<int>        (sp, "subsample_step", 0,            false);
        cfg.spline.bc            = getOrDefault<std::string>(sp, "bc",             "not_a_knot", false);
        if (cfg.spline.bc != "natural" && cfg.spline.bc != "not_a_knot" && cfg.spline.bc != "clamped") {
            throw ConfigException(
                "ConfigLoader: filter.spline.bc must be 'natural', 'not_a_knot', or 'clamped', got '"
                + cfg.spline.bc + "'.");
        }
    }

    return cfg;
}

// -----------------------------------------------------------------------------
//  FilterConfigLoader::parsePlots
// -----------------------------------------------------------------------------

FilterPlotConfig FilterConfigLoader::parsePlots(const nlohmann::json& j)
{
    FilterPlotConfig cfg;

    if (j.contains("enabled")) {
        const auto& e = j["enabled"];
        if (e.contains("filter_overlay"))            cfg.filterOverlay          = e["filter_overlay"].get<bool>();
        if (e.contains("filter_overlay_residuals"))  cfg.filterOverlayResiduals = e["filter_overlay_residuals"].get<bool>();
        if (e.contains("filter_residuals"))          cfg.filterResiduals        = e["filter_residuals"].get<bool>();
        if (e.contains("filter_residuals_acf"))      cfg.filterResidualsAcf     = e["filter_residuals_acf"].get<bool>();
        if (e.contains("residuals_histogram"))       cfg.residualsHistogram     = e["residuals_histogram"].get<bool>();
        if (e.contains("residuals_qq"))              cfg.residualsQq            = e["residuals_qq"].get<bool>();
    }

    return cfg;
}

} // namespace loki
