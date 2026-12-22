#include "loki/kalman/kalmanConfigLoader.hpp"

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
//  KalmanConfigLoader::load
// -----------------------------------------------------------------------------

KalmanAppConfig KalmanConfigLoader::load(const std::filesystem::path& jsonPath)
{
    KalmanAppConfig cfg;
    const json j = ConfigLoader::loadBase(jsonPath, cfg);

    cfg.kalman      = parse(j.value("kalman", json::object()));
    cfg.kalmanPlots = parsePlots(j.value("plots", json::object()));

    return cfg;
}

// -----------------------------------------------------------------------------
//  KalmanConfigLoader::parse
// -----------------------------------------------------------------------------

KalmanConfig KalmanConfigLoader::parse(const nlohmann::json& j)
{
    KalmanConfig cfg;

    cfg.gapFillStrategy  = getOrDefault<std::string>(j, "gap_fill_strategy",  "auto", false);
    cfg.gapFillMaxLength = getOrDefault<int>        (j, "gap_fill_max_length", 0,     false);
    cfg.model            = getOrDefault<std::string>(j, "model",    "local_level",    false);
    cfg.smoother         = getOrDefault<std::string>(j, "smoother", "rts",            false);
    cfg.significanceLevel= getOrDefault<double>     (j, "significance_level", 0.05,  false);

    if (cfg.model != "local_level"
        && cfg.model != "local_trend"
        && cfg.model != "constant_velocity") {
        throw ConfigException(
            "ConfigLoader: kalman.model '" + cfg.model + "' not recognised. "
            "Valid: local_level, local_trend, constant_velocity.");
    }

    if (cfg.smoother != "none" && cfg.smoother != "rts") {
        throw ConfigException(
            "ConfigLoader: kalman.smoother '" + cfg.smoother + "' not recognised. "
            "Valid: none, rts.");
    }

    if (cfg.gapFillStrategy != "auto"
        && cfg.gapFillStrategy != "linear"
        && cfg.gapFillStrategy != "median_year"
        && cfg.gapFillStrategy != "none") {
        throw ConfigException(
            "ConfigLoader: kalman.gap_fill_strategy '" + cfg.gapFillStrategy
            + "' not recognised. Valid: auto, linear, median_year, none.");
    }

    if (cfg.gapFillMaxLength < 0) {
        throw ConfigException(
            "ConfigLoader: kalman.gap_fill_max_length must be >= 0, got "
            + std::to_string(cfg.gapFillMaxLength) + ".");
    }

    if (cfg.significanceLevel <= 0.0 || cfg.significanceLevel >= 1.0) {
        throw ConfigException(
            "ConfigLoader: kalman.significance_level must be in (0, 1), got "
            + std::to_string(cfg.significanceLevel) + ".");
    }

    // ---- noise sub-section --------------------------------------------------
    if (j.contains("noise")) {
        const auto& n = j.at("noise");

        cfg.noise.estimation = getOrDefault<std::string>(n, "estimation", "manual", false);
        if (cfg.noise.estimation != "manual"
            && cfg.noise.estimation != "heuristic"
            && cfg.noise.estimation != "em") {
            throw ConfigException(
                "ConfigLoader: kalman.noise.estimation '" + cfg.noise.estimation
                + "' not recognised. Valid: manual, heuristic, em.");
        }

        cfg.noise.Q               = getOrDefault<double>(n, "Q",               1.0,    false);
        cfg.noise.R               = getOrDefault<double>(n, "R",               1.0,    false);
        cfg.noise.smoothingFactor = getOrDefault<double>(n, "smoothing_factor", 10.0,  false);
        cfg.noise.QInit           = getOrDefault<double>(n, "Q_init",           1.0,   false);
        cfg.noise.RInit           = getOrDefault<double>(n, "R_init",           1.0,   false);
        cfg.noise.emMaxIter       = getOrDefault<int>   (n, "em_max_iter",      100,   false);
        cfg.noise.emTol           = getOrDefault<double>(n, "em_tol",           1.0e-6,false);

        if (cfg.noise.Q <= 0.0) {
            throw ConfigException(
                "ConfigLoader: kalman.noise.Q must be > 0, got "
                + std::to_string(cfg.noise.Q) + ".");
        }
        if (cfg.noise.R <= 0.0) {
            throw ConfigException(
                "ConfigLoader: kalman.noise.R must be > 0, got "
                + std::to_string(cfg.noise.R) + ".");
        }
        if (cfg.noise.QInit <= 0.0) {
            throw ConfigException(
                "ConfigLoader: kalman.noise.Q_init must be > 0, got "
                + std::to_string(cfg.noise.QInit) + ".");
        }
        if (cfg.noise.RInit <= 0.0) {
            throw ConfigException(
                "ConfigLoader: kalman.noise.R_init must be > 0, got "
                + std::to_string(cfg.noise.RInit) + ".");
        }
        if (cfg.noise.smoothingFactor <= 0.0) {
            throw ConfigException(
                "ConfigLoader: kalman.noise.smoothing_factor must be > 0, got "
                + std::to_string(cfg.noise.smoothingFactor) + ".");
        }
        if (cfg.noise.emMaxIter < 1) {
            throw ConfigException(
                "ConfigLoader: kalman.noise.em_max_iter must be >= 1, got "
                + std::to_string(cfg.noise.emMaxIter) + ".");
        }
        if (cfg.noise.emTol <= 0.0) {
            throw ConfigException(
                "ConfigLoader: kalman.noise.em_tol must be > 0, got "
                + std::to_string(cfg.noise.emTol) + ".");
        }
    }

    // ---- forecast sub-section -----------------------------------------------
    if (j.contains("forecast")) {
        const auto& f = j.at("forecast");
        cfg.forecast.steps           = getOrDefault<int>   (f, "steps",            0,    false);
        cfg.forecast.confidenceLevel = getOrDefault<double>(f, "confidence_level", 0.95, false);

        if (cfg.forecast.steps < 0) {
            throw ConfigException(
                "ConfigLoader: kalman.forecast.steps must be >= 0, got "
                + std::to_string(cfg.forecast.steps) + ".");
        }
        if (cfg.forecast.confidenceLevel <= 0.0 || cfg.forecast.confidenceLevel >= 1.0) {
            throw ConfigException(
                "ConfigLoader: kalman.forecast.confidence_level must be in (0, 1), got "
                + std::to_string(cfg.forecast.confidenceLevel) + ".");
        }
    }

    return cfg;
}

// -----------------------------------------------------------------------------
//  KalmanConfigLoader::parsePlots
// -----------------------------------------------------------------------------

KalmanPlotConfig KalmanConfigLoader::parsePlots(const nlohmann::json& j)
{
    KalmanPlotConfig cfg;

    if (j.contains("kalman_overlay"))      cfg.kalmanOverlay      = j["kalman_overlay"].get<bool>();
    if (j.contains("kalman_innovations"))  cfg.kalmanInnovations  = j["kalman_innovations"].get<bool>();
    if (j.contains("kalman_gain"))         cfg.kalmanGain         = j["kalman_gain"].get<bool>();
    if (j.contains("kalman_uncertainty"))  cfg.kalmanUncertainty  = j["kalman_uncertainty"].get<bool>();
    if (j.contains("kalman_forecast"))     cfg.kalmanForecast     = j["kalman_forecast"].get<bool>();
    if (j.contains("kalman_diagnostics"))  cfg.kalmanDiagnostics  = j["kalman_diagnostics"].get<bool>();

    return cfg;
}

} // namespace loki
