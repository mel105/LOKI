#include "loki/regression/regressionConfigLoader.hpp"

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
//  RegressionConfigLoader::load
// -----------------------------------------------------------------------------

RegressionAppConfig RegressionConfigLoader::load(const std::filesystem::path& jsonPath)
{
    RegressionAppConfig cfg;
    const json j = ConfigLoader::loadBase(jsonPath, cfg);

    cfg.regression      = parse(j.value("regression", json::object()));
    cfg.regressionPlots = parsePlots(j.value("plots", json::object()));

    return cfg;
}

// -----------------------------------------------------------------------------
//  RegressionConfigLoader::parse
// -----------------------------------------------------------------------------

RegressionConfig RegressionConfigLoader::parse(const nlohmann::json& j)
{
    RegressionConfig cfg;

    const std::string method = getOrDefault<std::string>(j, "method", "linear", false);
    if      (method == "linear")      cfg.method = RegressionMethodEnum::LINEAR;
    else if (method == "polynomial")  cfg.method = RegressionMethodEnum::POLYNOMIAL;
    else if (method == "harmonic")    cfg.method = RegressionMethodEnum::HARMONIC;
    else if (method == "trend")       cfg.method = RegressionMethodEnum::TREND;
    else if (method == "robust")      cfg.method = RegressionMethodEnum::ROBUST;
    else if (method == "calibration") cfg.method = RegressionMethodEnum::CALIBRATION;
    else if (method == "nonlinear")   cfg.method = RegressionMethodEnum::NONLINEAR;
    else {
        LOKI_WARNING("Config 'regression.method' unknown value '" + method + "' -- using 'linear'.");
        cfg.method = RegressionMethodEnum::LINEAR;
    }

    cfg.polynomialDegree  = getOrDefault<int>        (j, "polynomial_degree",  1,          false);
    cfg.harmonicTerms     = getOrDefault<int>        (j, "harmonic_terms",     2,          false);
    cfg.period            = getOrDefault<double>     (j, "period",             365.25,     false);
    cfg.robust            = getOrDefault<bool>       (j, "robust",             false,      false);
    cfg.robustIterations  = getOrDefault<int>        (j, "robust_iterations",  10,         false);
    cfg.robustWeightFn    = getOrDefault<std::string>(j, "robust_weight_fn",   "bisquare", false);
    cfg.computePrediction = getOrDefault<bool>       (j, "compute_prediction", false,      false);
    cfg.predictionHorizon = getOrDefault<double>     (j, "prediction_horizon", 0.0,        false);
    cfg.confidenceLevel   = getOrDefault<double>     (j, "confidence_level",   0.95,       false);
    cfg.significanceLevel = getOrDefault<double>     (j, "significance_level", 0.05,       false);
    cfg.cvFolds           = getOrDefault<int>        (j, "cv_folds",           10,         false);

    if (j.contains("gap_filling")) {
        const auto& gf = j.at("gap_filling");
        cfg.gapFilling.strategy      = getOrDefault<std::string>(gf, "strategy",        "linear", false);
        cfg.gapFilling.maxFillLength = getOrDefault<int>        (gf, "max_fill_length", 0,        false);
    }

    if (cfg.polynomialDegree < 1) {
        throw ConfigException(
            "ConfigLoader: regression.polynomial_degree must be >= 1, got "
            + std::to_string(cfg.polynomialDegree) + ".");
    }
    if (cfg.harmonicTerms < 1) {
        throw ConfigException(
            "ConfigLoader: regression.harmonic_terms must be >= 1, got "
            + std::to_string(cfg.harmonicTerms) + ".");
    }
    if (cfg.confidenceLevel <= 0.0 || cfg.confidenceLevel >= 1.0) {
        throw ConfigException(
            "ConfigLoader: regression.confidence_level must be in (0, 1), got "
            + std::to_string(cfg.confidenceLevel) + ".");
    }

    if (j.contains("nonlinear")) {
        const auto& nl = j.at("nonlinear");
        const std::string nlModel = getOrDefault<std::string>(nl, "model", "exponential", false);
        if      (nlModel == "exponential") cfg.nonlinear.model = NonlinearModelEnum::EXPONENTIAL;
        else if (nlModel == "logistic")    cfg.nonlinear.model = NonlinearModelEnum::LOGISTIC;
        else if (nlModel == "gaussian")    cfg.nonlinear.model = NonlinearModelEnum::GAUSSIAN;
        else {
            LOKI_WARNING("Config 'regression.nonlinear.model' unknown value '"
                         + nlModel + "' -- using 'exponential'.");
            cfg.nonlinear.model = NonlinearModelEnum::EXPONENTIAL;
        }

        if (nl.contains("initial_params"))
            cfg.nonlinear.initialParams = nl.at("initial_params").get<std::vector<double>>();

        cfg.nonlinear.maxIterations   = getOrDefault<int>   (nl, "max_iterations",   100,    false);
        cfg.nonlinear.gradTol         = getOrDefault<double>(nl, "grad_tol",         1.0e-8, false);
        cfg.nonlinear.stepTol         = getOrDefault<double>(nl, "step_tol",         1.0e-8, false);
        cfg.nonlinear.lambdaInit      = getOrDefault<double>(nl, "lambda_init",      1.0e-3, false);
        cfg.nonlinear.lambdaFactor    = getOrDefault<double>(nl, "lambda_factor",    10.0,   false);
        cfg.nonlinear.confidenceLevel = getOrDefault<double>(nl, "confidence_level", 0.95,   false);
    }

    return cfg;
}

// -----------------------------------------------------------------------------
//  RegressionConfigLoader::parsePlots
// -----------------------------------------------------------------------------

RegressionPlotConfig RegressionConfigLoader::parsePlots(const nlohmann::json& j)
{
    RegressionPlotConfig cfg;

    if (j.contains("enabled")) {
        const auto& e = j["enabled"];
        if (e.contains("regression_overlay"))       cfg.regressionOverlay      = e["regression_overlay"].get<bool>();
        if (e.contains("regression_residuals"))     cfg.regressionResiduals    = e["regression_residuals"].get<bool>();
        if (e.contains("regression_cdf_plot"))      cfg.regressionCdfPlot      = e["regression_cdf_plot"].get<bool>();
        if (e.contains("regression_qq_bands"))      cfg.regressionQqBands      = e["regression_qq_bands"].get<bool>();
        if (e.contains("regression_residual_acf"))  cfg.regressionResidualAcf  = e["regression_residual_acf"].get<bool>();
        if (e.contains("regression_residual_hist")) cfg.regressionResidualHist = e["regression_residual_hist"].get<bool>();
        if (e.contains("regression_influence"))     cfg.regressionInfluence    = e["regression_influence"].get<bool>();
        if (e.contains("regression_leverage"))      cfg.regressionLeverage     = e["regression_leverage"].get<bool>();
    }

    return cfg;
}

} // namespace loki
