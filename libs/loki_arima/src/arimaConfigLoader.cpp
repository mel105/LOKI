#include "loki/arima/arimaConfigLoader.hpp"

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
//  ArimaConfigLoader::load
// -----------------------------------------------------------------------------

ArimaAppConfig ArimaConfigLoader::load(const std::filesystem::path& jsonPath)
{
    ArimaAppConfig cfg;
    const json j = ConfigLoader::loadBase(jsonPath, cfg);

    cfg.arima      = parse(j.value("arima", json::object()));
    cfg.arimaPlots = parsePlots(j.value("plots", json::object()));

    return cfg;
}

// -----------------------------------------------------------------------------
//  ArimaConfigLoader::parse
// -----------------------------------------------------------------------------

ArimaConfig ArimaConfigLoader::parse(const nlohmann::json& j)
{
    ArimaConfig cfg;

    cfg.gapFillStrategy  = getOrDefault<std::string>(j, "gap_fill_strategy",   "linear", false);
    cfg.gapFillMaxLength = getOrDefault<int>        (j, "gap_fill_max_length", 0,        false);

    if (j.contains("deseasonalization")) {
        const auto& ds = j.at("deseasonalization");
        cfg.deseasonalization.strategy          = getOrDefault<std::string>(ds, "strategy",              "median_year", false);
        cfg.deseasonalization.maWindowSize       = getOrDefault<int>        (ds, "ma_window_size",        1461,          false);
        cfg.deseasonalization.medianYearMinYears = getOrDefault<int>        (ds, "median_year_min_years", 5,             false);
    }

    cfg.autoOrder = getOrDefault<bool>       (j, "auto_order", true,  false);
    cfg.p         = getOrDefault<int>        (j, "p",          1,     false);
    cfg.d         = getOrDefault<int>        (j, "d",          -1,    false);
    cfg.q         = getOrDefault<int>        (j, "q",          0,     false);
    cfg.maxP      = getOrDefault<int>        (j, "max_p",      5,     false);
    cfg.maxQ      = getOrDefault<int>        (j, "max_q",      5,     false);
    cfg.criterion = getOrDefault<std::string>(j, "criterion",  "aic", false);

    if (cfg.criterion != "aic" && cfg.criterion != "bic") {
        throw ConfigException(
            "ConfigLoader: arima.criterion must be 'aic' or 'bic', got '"
            + cfg.criterion + "'.");
    }
    if (cfg.d < -1 || cfg.d > 2) {
        throw ConfigException(
            "ConfigLoader: arima.d must be -1, 0, 1, or 2, got "
            + std::to_string(cfg.d) + ".");
    }
    if (cfg.maxP < 0 || cfg.maxQ < 0) {
        throw ConfigException(
            "ConfigLoader: arima.max_p and max_q must be >= 0.");
    }

    if (j.contains("seasonal")) {
        const auto& s = j.at("seasonal");
        cfg.seasonal.P = getOrDefault<int>(s, "P", 0, false);
        cfg.seasonal.D = getOrDefault<int>(s, "D", 0, false);
        cfg.seasonal.Q = getOrDefault<int>(s, "Q", 0, false);
        cfg.seasonal.s = getOrDefault<int>(s, "s", 0, false);
        if (cfg.seasonal.s < 0) {
            throw ConfigException(
                "ConfigLoader: arima.seasonal.s must be >= 0, got "
                + std::to_string(cfg.seasonal.s) + ".");
        }
    }

    if (j.contains("fitter")) {
        const auto& f = j.at("fitter");
        cfg.fitter.method        = getOrDefault<std::string>(f, "method",         "css",    false);
        cfg.fitter.maxIterations = getOrDefault<int>        (f, "max_iterations", 200,      false);
        cfg.fitter.tol           = getOrDefault<double>     (f, "tol",            1.0e-8,   false);
        if (cfg.fitter.method != "css") {
            LOKI_WARNING("ConfigLoader: arima.fitter.method '" + cfg.fitter.method
                         + "' not yet implemented -- will fall back to 'css'.");
        }
    }

    cfg.computeForecast   = getOrDefault<bool>  (j, "compute_forecast",  false, false);
    cfg.forecastTail      = getOrDefault<int>   (j, "forecast_tail",      1461, false);
    cfg.forecastHorizon   = getOrDefault<double>(j, "forecast_horizon",    0.0, false);
    cfg.confidenceLevel   = getOrDefault<double>(j, "confidence_level",   0.95, false);
    cfg.significanceLevel = getOrDefault<double>(j, "significance_level", 0.05, false);

    if (cfg.confidenceLevel <= 0.0 || cfg.confidenceLevel >= 1.0) {
        throw ConfigException(
            "ConfigLoader: arima.confidence_level must be in (0, 1), got "
            + std::to_string(cfg.confidenceLevel) + ".");
    }
    if (cfg.significanceLevel <= 0.0 || cfg.significanceLevel >= 1.0) {
        throw ConfigException(
            "ConfigLoader: arima.significance_level must be in (0, 1), got "
            + std::to_string(cfg.significanceLevel) + ".");
    }

    return cfg;
}

// -----------------------------------------------------------------------------
//  ArimaConfigLoader::parsePlots
// -----------------------------------------------------------------------------

ArimaPlotConfig ArimaConfigLoader::parsePlots(const nlohmann::json& j)
{
    ArimaPlotConfig cfg;

    if (j.contains("enabled")) {
        const auto& e = j["enabled"];
        if (e.contains("arima_overlay"))     cfg.arimaOverlay     = e["arima_overlay"].get<bool>();
        if (e.contains("arima_forecast"))    cfg.arimaForecast    = e["arima_forecast"].get<bool>();
        if (e.contains("arima_diagnostics")) cfg.arimaDiagnostics = e["arima_diagnostics"].get<bool>();
    }

    return cfg;
}

} // namespace loki
