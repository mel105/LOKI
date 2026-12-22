#include "loki/core/configLoader.hpp"
#include "loki/core/duration.hpp"

#include "loki/core/exceptions.hpp"
#include "loki/core/logger.hpp"

#include <nlohmann/json.hpp>

#include <cstdlib>
#include <fstream>
#include <sstream>

using namespace loki;

namespace loki {

using json = nlohmann::json;

namespace {

template<typename T>
T getOrDefault(const json& j, const std::string& key, const T& defaultVal,
               bool warnIfMissing = true)
{
    if (!j.contains(key)) {
        if (warnIfMissing) LOKI_WARNING("Config key '" + key + "' not found -- using default.");
        return defaultVal;
    }
    return j.at(key).get<T>();
}

} // anonymous namespace

// -----------------------------------------------------------------------------
//  Public: load
// -----------------------------------------------------------------------------

AppConfig ConfigLoader::load(const std::filesystem::path& jsonPath)
{
    if (!std::filesystem::exists(jsonPath)) {
        throw FileNotFoundException(
            "ConfigLoader: config file not found: '" + jsonPath.string() + "'.");
    }

    std::ifstream ifs(jsonPath);
    if (!ifs.is_open()) {
        throw IoException(
            "ConfigLoader: cannot open config file: '" + jsonPath.string() + "'.");
    }

    json j;
    try { ifs >> j; }
    catch (const json::parse_error& e) {
        throw ParseException(
            std::string("ConfigLoader: JSON parse error in '")
            + jsonPath.string() + "': " + e.what());
    }

    LOKI_INFO("Loaded config: " + jsonPath.string());

    AppConfig cfg;
    cfg.workspace = _resolveWorkspace(j, jsonPath);

    if (!std::filesystem::exists(cfg.workspace)) {
        LOKI_WARNING("Workspace directory does not exist: '"
                     + cfg.workspace.string() + "' -- it will be created when needed.");
    }

    cfg.logDir       = cfg.workspace / "OUTPUT" / "LOG";
    cfg.csvDir       = cfg.workspace / "OUTPUT" / "CSV";
    cfg.imgDir       = cfg.workspace / "OUTPUT" / "IMG";
    cfg.protocolsDir = cfg.workspace / "OUTPUT" / "PROTOCOLS";

    const std::filesystem::path inputDir = cfg.workspace / "INPUT";

    cfg.input         = _parseInput        (j.value("input",        json::object()), inputDir);
    cfg.output        = _parseOutput       (j.value("output",       json::object()));
    cfg.homogeneity   = _parseHomogeneity  (j.value("homogeneity",  json::object()));
    cfg.outlier       = _parseOutlier      (j.value("outlier",      json::object()));
    cfg.filter        = _parseFilter       (j.value("filter",       json::object()));
    cfg.regression    = _parseRegression   (j.value("regression",   json::object()));
    cfg.plots         = _parsePlots        (j.value("plots",        json::object()));
    cfg.stats         = _parseStats        (j);
    cfg.stationarity  = _parseStationarity (j.value("stationarity", json::object()));
    cfg.arima         = _parseArima        (j.value("arima",        json::object()));
    cfg.ssa           = _parseSsa          (j.value("ssa",          json::object()));
    cfg.decomposition = _parseDecomposition(j.value("decomposition",json::object()));
    cfg.spectral      = _parseSpectral     (j.value("spectral",     json::object()));
    cfg.kalman        = _parseKalman       (j.value("kalman",       json::object()));
    cfg.qc            = _parseQc           (j.value("qc",           json::object()));
    cfg.clustering    = _parseClustering   (j.value("clustering",   json::object()));
    cfg.simulate      = _parseSimulate     (j.value("simulate",     json::object()));
    cfg.evt           = _parseEvt          (j.value("evt",          json::object()));
    cfg.kriging       = _parseKriging      (j.value("kriging",      json::object()));
    cfg.spline        = _parseSpline       (j.value("spline",       json::object()));
    cfg.spatial       = _parseSpatial      (j.value("spatial",      json::object()));
    cfg.geodesy       = _parseGeodesy      (j.value("geodesy",      json::object()));
    cfg.multivariate  = _parseMultivariate (j.value("multivariate", json::object()), inputDir);
    cfg.gnss          = _parseGnss         (j.value("gnss",         json::object()), cfg.workspace);

    return cfg;
}

// -----------------------------------------------------------------------------
//  Private: _parseInput
// -----------------------------------------------------------------------------

InputConfig ConfigLoader::_parseInput(const nlohmann::json& j,
                                      const std::filesystem::path& inputDir)
{
    InputConfig cfg;

    const bool hasSingle = j.contains("file");
    const bool hasList   = j.contains("files");
    const bool hasScan   = j.contains("scan_directory") &&
                           j.at("scan_directory").get<bool>();

    if (hasSingle) {
        cfg.mode = InputMode::SINGLE_FILE;
        cfg.file = _resolvePath(j.at("file").get<std::string>(), inputDir);
    } else if (hasList) {
        cfg.mode = InputMode::FILE_LIST;
        for (const auto& f : j.at("files"))
            cfg.files.push_back(_resolvePath(f.get<std::string>(), inputDir));
    } else if (hasScan) {
        cfg.mode    = InputMode::SCAN_DIRECTORY;
        cfg.scanDir = inputDir;
    } else {
        LOKI_WARNING("Config 'input': no 'file', 'files', or 'scan_directory' found -- "
                     "defaulting to SCAN_DIRECTORY on INPUT/.");
        cfg.mode    = InputMode::SCAN_DIRECTORY;
        cfg.scanDir = inputDir;
    }

    cfg.timeFormat  = _parseTimeFormat(getOrDefault<std::string>(j, "time_format", "gpst_seconds"));
    const std::string delimStr   = getOrDefault<std::string>(j, "delimiter",    ";");
    const std::string commentStr = getOrDefault<std::string>(j, "comment_char", "%");
    cfg.delimiter   = delimStr.empty()   ? ';' : delimStr.front();
    cfg.commentChar = commentStr.empty() ? '%' : commentStr.front();

    if (j.contains("columns")) {
        cfg.columns = j.at("columns").get<std::vector<int>>();
        cfg.columns.erase(
            std::remove_if(cfg.columns.begin(), cfg.columns.end(),
                           [](int c) { return c <= 1; }),
            cfg.columns.end());
    } else {
        LOKI_WARNING("Config 'input.columns' not specified -- all value columns will be loaded.");
    }

    if (j.contains("time_columns"))
        cfg.timeColumns = j.at("time_columns").get<std::vector<int>>();

    cfg.mergeStrategy = _parseMergeStrategy(getOrDefault<std::string>(j, "merge_strategy", "separate"));

    return cfg;
}

// -----------------------------------------------------------------------------
//  Private: _parseOutput
// -----------------------------------------------------------------------------

OutputConfig ConfigLoader::_parseOutput(const nlohmann::json& j)
{
    OutputConfig cfg;
    const std::string levelStr = getOrDefault<std::string>(j, "log_level", "info", false);
    if      (levelStr == "debug")   { cfg.logLevel = LogLevel::DEBUG;   }
    else if (levelStr == "info")    { cfg.logLevel = LogLevel::INFO;    }
    else if (levelStr == "warning") { cfg.logLevel = LogLevel::WARNING; }
    else if (levelStr == "error")   { cfg.logLevel = LogLevel::ERROR;   }
    else {
        LOKI_WARNING("Config 'output.log_level' unknown value '" + levelStr + "' -- using 'info'.");
        cfg.logLevel = LogLevel::INFO;
    }
    return cfg;
}

// -----------------------------------------------------------------------------
//  Private: _parseOutlierFilter
// -----------------------------------------------------------------------------

OutlierFilterConfig ConfigLoader::_parseOutlierFilter(const nlohmann::json& j,
                                                      double defaultMadMultiplier)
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

// -----------------------------------------------------------------------------
//  Private: _parseHomogeneity
// -----------------------------------------------------------------------------

HomogeneityConfig ConfigLoader::_parseHomogeneity(const nlohmann::json& j)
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
        cfg.preOutlier = _parseOutlierFilter(j.at("pre_outlier"), 5.0);

    if (j.contains("deseasonalization")) {
        const auto& ds = j.at("deseasonalization");
        cfg.deseasonalization.strategy           = getOrDefault<std::string>(ds, "strategy",              "median_year", false);
        cfg.deseasonalization.maWindowSize        = getOrDefault<int>        (ds, "ma_window_size",        365,           false);
        cfg.deseasonalization.medianYearMinYears  = getOrDefault<int>        (ds, "median_year_min_years", 5,             false);
    }

    if (j.contains("post_outlier"))
        cfg.postOutlier = _parseOutlierFilter(j.at("post_outlier"), 3.0);
   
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
//  Private: _parseOutlier
// -----------------------------------------------------------------------------

OutlierConfig ConfigLoader::_parseOutlier(const nlohmann::json& j)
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
//  Private: _parseFilter
// -----------------------------------------------------------------------------

FilterConfig ConfigLoader::_parseFilter(const nlohmann::json& j)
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
//  Private: _parseRegression
// -----------------------------------------------------------------------------

RegressionConfig ConfigLoader::_parseRegression(const nlohmann::json& j)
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
//  Private: _parsePlots
// -----------------------------------------------------------------------------

PlotConfig ConfigLoader::_parsePlots(const nlohmann::json& j)
{
    PlotConfig cfg;

    if (j.contains("output_format")) cfg.outputFormat = j["output_format"].get<std::string>();
    if (j.contains("time_format"))   cfg.timeFormat   = j["time_format"].get<std::string>();

    if (j.contains("plot_options")) {
        const auto& po = j["plot_options"];
        if (po.contains("acf_max_lag"))    cfg.options.acfMaxLag     = po["acf_max_lag"].get<int>();
        if (po.contains("histogram_bins")) cfg.options.histogramBins = po["histogram_bins"].get<int>();
    }

    if (j.contains("enabled")) {
        const auto& e = j["enabled"];

        // Generic
        if (e.contains("time_series"))  cfg.timeSeries  = e["time_series"].get<bool>();
        if (e.contains("comparison"))   cfg.comparison  = e["comparison"].get<bool>();
        if (e.contains("histogram"))    cfg.histogram   = e["histogram"].get<bool>();
        if (e.contains("acf"))          cfg.acf         = e["acf"].get<bool>();
        if (e.contains("pacf_plot"))    cfg.pacfPlot    = e["pacf_plot"].get<bool>();
        if (e.contains("qq_plot"))      cfg.qqPlot      = e["qq_plot"].get<bool>();
        if (e.contains("boxplot"))      cfg.boxplot     = e["boxplot"].get<bool>();

        // Outlier pipeline
        if (e.contains("original_series"))       cfg.originalSeries      = e["original_series"].get<bool>();
        if (e.contains("adjusted_series"))       cfg.adjustedSeries      = e["adjusted_series"].get<bool>();
        if (e.contains("homog_comparison"))      cfg.homogComparison     = e["homog_comparison"].get<bool>();
        if (e.contains("deseasonalized"))        cfg.deseasonalized      = e["deseasonalized"].get<bool>();
        if (e.contains("seasonal_overlay"))      cfg.seasonalOverlay     = e["seasonal_overlay"].get<bool>();
        if (e.contains("residuals_with_bounds")) cfg.residualsWithBounds = e["residuals_with_bounds"].get<bool>();
        if (e.contains("outlier_overlay"))       cfg.outlierOverlay      = e["outlier_overlay"].get<bool>();
        if (e.contains("leverage_plot"))         cfg.leveragePlot        = e["leverage_plot"].get<bool>();

        // Homogeneity pipeline
        if (e.contains("change_points"))    cfg.changePoints    = e["change_points"].get<bool>();
        if (e.contains("shift_magnitudes")) cfg.shiftMagnitudes = e["shift_magnitudes"].get<bool>();
        if (e.contains("correction_curve")) cfg.correctionCurve = e["correction_curve"].get<bool>();

        // Filter pipeline
        if (e.contains("filter_overlay"))            cfg.filterOverlay          = e["filter_overlay"].get<bool>();
        if (e.contains("filter_overlay_residuals"))  cfg.filterOverlayResiduals = e["filter_overlay_residuals"].get<bool>();
        if (e.contains("filter_residuals"))          cfg.filterResiduals        = e["filter_residuals"].get<bool>();
        if (e.contains("filter_residuals_acf"))      cfg.filterResidualsAcf     = e["filter_residuals_acf"].get<bool>();
        if (e.contains("residuals_histogram"))       cfg.residualsHistogram     = e["residuals_histogram"].get<bool>();
        if (e.contains("residuals_qq"))              cfg.residualsQq            = e["residuals_qq"].get<bool>();

        // Regression pipeline
        if (e.contains("regression_overlay"))       cfg.regressionOverlay      = e["regression_overlay"].get<bool>();
        if (e.contains("regression_residuals"))     cfg.regressionResiduals    = e["regression_residuals"].get<bool>();
        if (e.contains("regression_cdf_plot"))      cfg.regressionCdfPlot      = e["regression_cdf_plot"].get<bool>();
        if (e.contains("regression_qq_bands"))      cfg.regressionQqBands      = e["regression_qq_bands"].get<bool>();
        if (e.contains("regression_residual_acf"))  cfg.regressionResidualAcf  = e["regression_residual_acf"].get<bool>();
        if (e.contains("regression_residual_hist")) cfg.regressionResidualHist = e["regression_residual_hist"].get<bool>();
        if (e.contains("regression_influence"))     cfg.regressionInfluence    = e["regression_influence"].get<bool>();
        if (e.contains("regression_leverage"))      cfg.regressionLeverage     = e["regression_leverage"].get<bool>();

        // Arima pipeline
        if (e.contains("arima_overlay"))     cfg.arimaOverlay     = e["arima_overlay"].get<bool>();
        if (e.contains("arima_forecast"))    cfg.arimaForecast    = e["arima_forecast"].get<bool>();
        if (e.contains("arima_diagnostics")) cfg.arimaDiagnostics = e["arima_diagnostics"].get<bool>();

        // SSA pipeline
        if (e.contains("ssa_scree"))          cfg.ssaScree          = e["ssa_scree"].get<bool>();
        if (e.contains("ssa_wcorr"))          cfg.ssaWCorr          = e["ssa_wcorr"].get<bool>();
        if (e.contains("ssa_components"))     cfg.ssaComponents     = e["ssa_components"].get<bool>();
        if (e.contains("ssa_reconstruction")) cfg.ssaReconstruction = e["ssa_reconstruction"].get<bool>();

        // Decomposition pipeline
        if (e.contains("decomp_overlay"))     cfg.decompOverlay     = e["decomp_overlay"].get<bool>();
        if (e.contains("decomp_panels"))      cfg.decompPanels      = e["decomp_panels"].get<bool>();
        if (e.contains("decomp_diagnostics")) cfg.decompDiagnostics = e["decomp_diagnostics"].get<bool>();

        // Spectral pipeline (readable from "enabled" block)
        if (e.contains("spectral_psd"))         cfg.spectralPsd         = e["spectral_psd"].get<bool>();
        if (e.contains("spectral_peaks"))       cfg.spectralPeaks       = e["spectral_peaks"].get<bool>();
        if (e.contains("spectral_spectrogram")) cfg.spectralSpectrogram = e["spectral_spectrogram"].get<bool>();

        // Multivariate pipeline plots
        if (e.contains("correlation_matrix"))  cfg.mvCorrelationMatrix = e["correlation_matrix"].get<bool>();
        if (e.contains("ccf_heatmap"))         cfg.mvCcfHeatmap        = e["ccf_heatmap"].get<bool>();
        if (e.contains("pca_scree"))           cfg.mvPcaScree          = e["pca_scree"].get<bool>();
        if (e.contains("pca_biplot"))          cfg.mvPcaBiplot         = e["pca_biplot"].get<bool>();
        if (e.contains("pca_scores"))          cfg.mvPcaScores         = e["pca_scores"].get<bool>();
        if (e.contains("mssa_eigenvalues"))    cfg.mvMssaEigenvalues   = e["mssa_eigenvalues"].get<bool>();
        if (e.contains("mssa_components"))     cfg.mvMssaComponents    = e["mssa_components"].get<bool>();
        if (e.contains("var_coefficients"))    cfg.mvVarCoefficients   = e["var_coefficients"].get<bool>();
        if (e.contains("var_residuals"))       cfg.mvVarResiduals      = e["var_residuals"].get<bool>();
        if (e.contains("granger_heatmap"))     cfg.mvGrangerHeatmap    = e["granger_heatmap"].get<bool>();
        if (e.contains("factor_loadings"))     cfg.mvFactorLoadings    = e["factor_loadings"].get<bool>();
        if (e.contains("cca_scores"))          cfg.mvCcaScores         = e["cca_scores"].get<bool>();
        if (e.contains("lda_boundaries"))      cfg.mvLdaBoundaries     = e["lda_boundaries"].get<bool>();
        // -- Multivariate fáza 4 plots ----------------------------------------
        if (e.contains("factor_heatmap"))       cfg.mvFactorHeatmap      = e["factor_heatmap"].get<bool>();
        if (e.contains("factor_scores"))        cfg.mvFactorScores       = e["factor_scores"].get<bool>();
        if (e.contains("cca_correlations"))     cfg.mvCcaCorrelations    = e["cca_correlations"].get<bool>();
        if (e.contains("cca_scatter_pairs"))    cfg.mvCcaScatterPairs    = e["cca_scatter_pairs"].get<bool>();
        if (e.contains("lda_projection"))       cfg.mvLdaProjection      = e["lda_projection"].get<bool>();
        if (e.contains("lda_confusion"))        cfg.mvLdaConfusion       = e["lda_confusion"].get<bool>();
        if (e.contains("mahalanobis_dist"))     cfg.mvMahalanobisDist    = e["mahalanobis_dist"].get<bool>();
        if (e.contains("mahalanobis_qq"))       cfg.mvMahalanobisQq      = e["mahalanobis_qq"].get<bool>();
        if (e.contains("manova_eigenvalues"))   cfg.mvManovaEigenvalues  = e["manova_eigenvalues"].get<bool>();
        if (e.contains("manova_summary"))       cfg.mvManovaSummary      = e["manova_summary"].get<bool>();
    }

    // Spectral flags at top level of "plots" block (used by spectral.json)
    if (j.contains("spectral_psd"))         cfg.spectralPsd         = j["spectral_psd"].get<bool>();
    if (j.contains("spectral_peaks"))       cfg.spectralPeaks       = j["spectral_peaks"].get<bool>();
    if (j.contains("spectral_amplitude"))   cfg.spectralAmplitude   = j["spectral_amplitude"].get<bool>();
    if (j.contains("spectral_phase"))       cfg.spectralPhase       = j["spectral_phase"].get<bool>();
    if (j.contains("spectral_spectrogram")) cfg.spectralSpectrogram = j["spectral_spectrogram"].get<bool>();

    // Kalman flags at top level of "plots" block
    if (j.contains("kalman_overlay"))      cfg.kalmanOverlay      = j["kalman_overlay"].get<bool>();
    if (j.contains("kalman_innovations"))  cfg.kalmanInnovations  = j["kalman_innovations"].get<bool>();
    if (j.contains("kalman_gain"))         cfg.kalmanGain         = j["kalman_gain"].get<bool>();
    if (j.contains("kalman_uncertainty"))  cfg.kalmanUncertainty  = j["kalman_uncertainty"].get<bool>();
    if (j.contains("kalman_forecast"))     cfg.kalmanForecast     = j["kalman_forecast"].get<bool>();
    if (j.contains("kalman_diagnostics"))  cfg.kalmanDiagnostics  = j["kalman_diagnostics"].get<bool>();

    // SSA flags at top level of "plots" block (used by ssa.json); the same
    // keys inside "enabled" are read above for backward compatibility.
    if (j.contains("ssa_scree"))          cfg.ssaScree          = j["ssa_scree"].get<bool>();
    if (j.contains("ssa_wcorr"))          cfg.ssaWCorr          = j["ssa_wcorr"].get<bool>();
    if (j.contains("ssa_components"))     cfg.ssaComponents     = j["ssa_components"].get<bool>();
    if (j.contains("ssa_reconstruction")) cfg.ssaReconstruction = j["ssa_reconstruction"].get<bool>();

    // Geodesy flags at top level of "plots" block
    if (j.contains("geod_covariance_panel")) cfg.geodCovariancePanel = j["geod_covariance_panel"].get<bool>();
    if (j.contains("geod_distance_bar"))     cfg.geodDistanceBar     = j["geod_distance_bar"].get<bool>();

    // QC flags at top level of "plots" block
    if (j.contains("qc_coverage"))  cfg.qcCoverage  = j["qc_coverage"].get<bool>();
    if (j.contains("qc_histogram")) cfg.qcHistogram = j["qc_histogram"].get<bool>();
    if (j.contains("qc_acf"))       cfg.qcAcf       = j["qc_acf"].get<bool>();

    // Clustering flags at top level of "plots" block
    if (j.contains("clustering_labels"))     cfg.clusteringLabels     = j["clustering_labels"].get<bool>();
    if (j.contains("clustering_scatter"))    cfg.clusteringScatter    = j["clustering_scatter"].get<bool>();
    if (j.contains("clustering_silhouette")) cfg.clusteringSilhouette = j["clustering_silhouette"].get<bool>();

    // Simulate flags at top level of "plots" block
    if (j.contains("simulate_overlay"))        cfg.simulateOverlay       = j["simulate_overlay"].get<bool>();
    if (j.contains("simulate_envelope"))       cfg.simulateEnvelope      = j["simulate_envelope"].get<bool>();
    if (j.contains("simulate_bootstrap_dist")) cfg.simulateBootstrapDist = j["simulate_bootstrap_dist"].get<bool>();
    if (j.contains("simulate_acf_comparison")) cfg.simulateAcfComparison = j["simulate_acf_comparison"].get<bool>();

    // EVT flags at top level of "plots" block
    if (j.contains("evt_mean_excess"))   cfg.evtMeanExcess   = j["evt_mean_excess"].get<bool>();
    if (j.contains("evt_stability"))     cfg.evtStability    = j["evt_stability"].get<bool>();
    if (j.contains("evt_return_levels")) cfg.evtReturnLevels = j["evt_return_levels"].get<bool>();
    if (j.contains("evt_exceedances"))   cfg.evtExceedances  = j["evt_exceedances"].get<bool>();
    if (j.contains("evt_gpd_fit"))       cfg.evtGpdFit       = j["evt_gpd_fit"].get<bool>();

    // Kriging flags at top level of "plots" block
    if (j.contains("kriging_variogram"))   cfg.krigingVariogram   = j["kriging_variogram"].get<bool>();
    if (j.contains("kriging_predictions")) cfg.krigingPredictions = j["kriging_predictions"].get<bool>();
    if (j.contains("kriging_crossval"))    cfg.krigingCrossval    = j["kriging_crossval"].get<bool>();

    // Spline flags at top level of "plots" block 
    if (j.contains("spline_overlay"))     cfg.splineOverlay     = j["spline_overlay"].get<bool>();
    if (j.contains("spline_residuals"))   cfg.splineResiduals   = j["spline_residuals"].get<bool>();
    if (j.contains("spline_basis"))       cfg.splineBasis       = j["spline_basis"].get<bool>();
    if (j.contains("spline_knots"))       cfg.splineKnots       = j["spline_knots"].get<bool>();
    if (j.contains("spline_cv"))          cfg.splineCv          = j["spline_cv"].get<bool>();
    if (j.contains("spline_diagnostics")) cfg.splineDiagnostics = j["spline_diagnostics"].get<bool>();

    // Spatial pipeline plots 
    if (j.contains("spatial_heatmap"))   cfg.spatialHeatmap   = j["spatial_heatmap"].get<bool>();
    if (j.contains("spatial_scatter"))   cfg.spatialScatter   = j["spatial_scatter"].get<bool>();
    if (j.contains("spatial_variogram")) cfg.spatialVariogram = j["spatial_variogram"].get<bool>();
    if (j.contains("spatial_crossval"))  cfg.spatialCrossval  = j["spatial_crossval"].get<bool>();
    if (j.contains("spatial_variance"))  cfg.spatialVariance  = j["spatial_variance"].get<bool>();

    return cfg;
}

// -----------------------------------------------------------------------------
//  Private: _parseStats
// -----------------------------------------------------------------------------

StatsConfig ConfigLoader::_parseStats(const nlohmann::json& j)
{
    StatsConfig cfg;
    if (!j.contains("stats")) return cfg;

    const auto& s = j.at("stats");
    if (s.contains("enabled")) cfg.enabled = s.at("enabled").get<bool>();
    if (s.contains("hurst"))   cfg.hurst   = s.at("hurst").get<bool>();

    if (s.contains("nan_policy")) {
        const std::string p = s.at("nan_policy").get<std::string>();
        if      (p == "skip")      { cfg.nanPolicy = loki::NanPolicy::SKIP;      }
        else if (p == "throw")     { cfg.nanPolicy = loki::NanPolicy::THROW;     }
        else if (p == "propagate") { cfg.nanPolicy = loki::NanPolicy::PROPAGATE; }
        else {
            throw ConfigException(
                "configLoader: unknown nan_policy value '" + p +
                "'. Expected: skip | throw | propagate.");
        }
    }
    return cfg;
}

// -----------------------------------------------------------------------------
//  Private: enum parsers
// -----------------------------------------------------------------------------

TimeFormat ConfigLoader::_parseTimeFormat(const std::string& s)
{
    if (s == "index")         return TimeFormat::INDEX;
    if (s == "gpst_seconds")  return TimeFormat::GPS_TOTAL_SECONDS;
    if (s == "gpst_week_sow") return TimeFormat::GPS_WEEK_SOW;
    if (s == "utc")           return TimeFormat::UTC;
    if (s == "mjd")           return TimeFormat::MJD;
    if (s == "unix")          return TimeFormat::UNIX;
    LOKI_WARNING("Config 'input.time_format' unknown value '" + s + "' -- using 'gpst_seconds'.");
    return TimeFormat::GPS_TOTAL_SECONDS;
}

MergeStrategy ConfigLoader::_parseMergeStrategy(const std::string& s)
{
    if (s == "separate") return MergeStrategy::SEPARATE;
    if (s == "merge")    return MergeStrategy::MERGE;
    LOKI_WARNING("Config 'input.merge_strategy' unknown value '" + s + "' -- using 'separate'.");
    return MergeStrategy::SEPARATE;
}

std::filesystem::path ConfigLoader::_resolveWorkspace(const nlohmann::json& j,
                                                       const std::filesystem::path& jsonPath)
{
    std::string raw;

    // Environment variable has priority so that one config works on every machine.
    const char* env = std::getenv(WORKSPACE_ENV_VAR);
    if (env != nullptr && env[0] != '\0') {
        raw = env;
        LOKI_INFO(std::string("Workspace taken from environment variable ")
                  + WORKSPACE_ENV_VAR + ": '" + raw + "'.");
    } else if (j.contains("workspace")) {
        if (!j.at("workspace").is_string()) {
            throw ConfigException(
                "ConfigLoader: key 'workspace' must be a string in '"
                + jsonPath.string() + "'.");
        }
        raw = j.at("workspace").get<std::string>();
    } else {
        throw ConfigException(
            "ConfigLoader: workspace is not defined -- set key 'workspace' in '"
            + jsonPath.string() + "' or environment variable "
            + WORKSPACE_ENV_VAR + ".");
    }

    if (raw.empty()) {
        throw ConfigException(
            "ConfigLoader: workspace path is empty (config '" + jsonPath.string() + "').");
    }

    // Relative paths are resolved against the current working directory.
    std::filesystem::path ws =
        std::filesystem::absolute(std::filesystem::path(raw)).lexically_normal();
    // lexically_normal() keeps a trailing separator for paths like "..".
    if (!ws.has_filename() && ws.has_parent_path() && ws != ws.root_path()) {
        ws = ws.parent_path();
    }
    return ws;
}

std::filesystem::path ConfigLoader::_resolvePath(const std::string& raw,
                                                  const std::filesystem::path& baseDir)
{
    const std::filesystem::path p(raw);
    return p.is_absolute() ? p : baseDir / p;
}

// -----------------------------------------------------------------------------
//  Private: _parseStationarity
// -----------------------------------------------------------------------------

StationarityConfig ConfigLoader::_parseStationarity(const nlohmann::json& j)
{
    StationarityConfig cfg;

    if (j.contains("deseasonalization")) {
        const auto& ds = j.at("deseasonalization");
        cfg.deseasonalization.strategy          = getOrDefault<std::string>(ds, "strategy",              "median_year", false);
        cfg.deseasonalization.maWindowSize       = getOrDefault<int>        (ds, "ma_window_size",        1461,          false);
        cfg.deseasonalization.medianYearMinYears = getOrDefault<int>        (ds, "median_year_min_years", 5,             false);
    }

    if (j.contains("differencing")) {
        const auto& d = j.at("differencing");
        cfg.differencing.apply = getOrDefault<bool>(d, "apply", false, false);
        cfg.differencing.order = getOrDefault<int> (d, "order", 1,     false);
        if (cfg.differencing.order < 1 || cfg.differencing.order > 2) {
            throw ConfigException(
                "ConfigLoader: stationarity.differencing.order must be 1 or 2, got "
                + std::to_string(cfg.differencing.order) + ".");
        }
    }

    if (j.contains("tests")) {
        const auto& t = j.at("tests");

        if (t.contains("adf")) {
            const auto& a = t.at("adf");
            cfg.tests.adfEnabled             = getOrDefault<bool>        (a, "enabled",            true,       false);
            cfg.tests.adf.trendType          = getOrDefault<std::string> (a, "trend_type",          "constant", false);
            cfg.tests.adf.lagSelection       = getOrDefault<std::string> (a, "lag_selection",       "aic",      false);
            cfg.tests.adf.maxLags            = getOrDefault<int>         (a, "max_lags",            -1,         false);
            cfg.tests.adf.significanceLevel  = getOrDefault<double>      (a, "significance_level",  0.05,       false);

            const std::string& tt = cfg.tests.adf.trendType;
            if (tt != "none" && tt != "constant" && tt != "trend") {
                throw ConfigException(
                    "ConfigLoader: stationarity.tests.adf.trend_type must be "
                    "'none', 'constant', or 'trend', got '" + tt + "'.");
            }
            const std::string& ls = cfg.tests.adf.lagSelection;
            if (ls != "aic" && ls != "bic" && ls != "fixed") {
                throw ConfigException(
                    "ConfigLoader: stationarity.tests.adf.lag_selection must be "
                    "'aic', 'bic', or 'fixed', got '" + ls + "'.");
            }
        }

        if (t.contains("kpss")) {
            const auto& k = t.at("kpss");
            cfg.tests.kpssEnabled            = getOrDefault<bool>        (k, "enabled",            true,    false);
            cfg.tests.kpss.trendType         = getOrDefault<std::string> (k, "trend_type",          "level", false);
            cfg.tests.kpss.lags              = getOrDefault<int>         (k, "lags",               -1,      false);
            cfg.tests.kpss.significanceLevel = getOrDefault<double>      (k, "significance_level",  0.05,   false);

            const std::string& tt = cfg.tests.kpss.trendType;
            if (tt != "level" && tt != "trend") {
                throw ConfigException(
                    "ConfigLoader: stationarity.tests.kpss.trend_type must be "
                    "'level' or 'trend', got '" + tt + "'.");
            }
        }

        if (t.contains("pp")) {
            const auto& p = t.at("pp");
            cfg.tests.ppEnabled              = getOrDefault<bool>        (p, "enabled",            true,       false);
            cfg.tests.pp.trendType           = getOrDefault<std::string> (p, "trend_type",          "constant", false);
            cfg.tests.pp.lags                = getOrDefault<int>         (p, "lags",               -1,         false);
            cfg.tests.pp.significanceLevel   = getOrDefault<double>      (p, "significance_level",  0.05,       false);

            const std::string& tt = cfg.tests.pp.trendType;
            if (tt != "none" && tt != "constant" && tt != "trend") {
                throw ConfigException(
                    "ConfigLoader: stationarity.tests.pp.trend_type must be "
                    "'none', 'constant', or 'trend', got '" + tt + "'.");
            }
        }

        if (t.contains("runs_test")) {
            const auto& r = t.at("runs_test");
            cfg.tests.runsTestEnabled = getOrDefault<bool>(r, "enabled", true, false);
        }
    }

    cfg.significanceLevel = getOrDefault<double>(j, "significance_level", 0.05, false);

    if (cfg.significanceLevel <= 0.0 || cfg.significanceLevel >= 1.0) {
        throw ConfigException(
            "ConfigLoader: stationarity.significance_level must be in (0, 1), got "
            + std::to_string(cfg.significanceLevel) + ".");
    }

    return cfg;
}

// -----------------------------------------------------------------------------
//  Private: _parseArima
// -----------------------------------------------------------------------------

ArimaConfig ConfigLoader::_parseArima(const nlohmann::json& j)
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
//  Private: _parseSsa
// -----------------------------------------------------------------------------

SsaConfig ConfigLoader::_parseSsa(const nlohmann::json& j)
{
    SsaConfig cfg;

    cfg.gapFillStrategy  = getOrDefault<std::string>(j, "gap_fill_strategy",  "linear", false);
    cfg.gapFillMaxLength = getOrDefault<int>        (j, "gap_fill_max_length", 0,        false);

    if (j.contains("deseasonalization")) {
        const auto& ds = j.at("deseasonalization");
        cfg.deseasonalization.strategy          = getOrDefault<std::string>(ds, "strategy",              "none", false);
        cfg.deseasonalization.maWindowSize       = getOrDefault<int>        (ds, "ma_window_size",        1461,   false);
        cfg.deseasonalization.medianYearMinYears = getOrDefault<int>        (ds, "median_year_min_years", 5,      false);
    }

    if (j.contains("window")) {
        const auto& w = j.at("window");
        cfg.window.windowLength     = getOrDefault<int>(w, "window_length",     0,     false);
        cfg.window.period           = getOrDefault<int>(w, "period",            0,     false);
        cfg.window.periodMultiplier = getOrDefault<int>(w, "period_multiplier", 2,     false);
        cfg.window.maxWindowLength  = getOrDefault<int>(w, "max_window_length", 20000, false);

        if (cfg.window.windowLength < 0) {
            throw ConfigException(
                "ConfigLoader: ssa.window.window_length must be >= 0, got "
                + std::to_string(cfg.window.windowLength) + ".");
        }
        if (cfg.window.period < 0) {
            throw ConfigException(
                "ConfigLoader: ssa.window.period must be >= 0, got "
                + std::to_string(cfg.window.period) + ".");
        }
        if (cfg.window.periodMultiplier < 1) {
            throw ConfigException(
                "ConfigLoader: ssa.window.period_multiplier must be >= 1, got "
                + std::to_string(cfg.window.periodMultiplier) + ".");
        }
        if (cfg.window.maxWindowLength < 2) {
            throw ConfigException(
                "ConfigLoader: ssa.window.max_window_length must be >= 2, got "
                + std::to_string(cfg.window.maxWindowLength) + ".");
        }
    }

    if (j.contains("grouping")) {
        const auto& g = j.at("grouping");
        cfg.grouping.method            = getOrDefault<std::string>(g, "method",             "wcorr", false);
        cfg.grouping.wcorrThreshold    = getOrDefault<double>     (g, "wcorr_threshold",    0.8,     false);
        cfg.grouping.kmeansK           = getOrDefault<int>        (g, "kmeans_k",           0,       false);
        cfg.grouping.varianceThreshold = getOrDefault<double>     (g, "variance_threshold", 0.95,    false);

        const std::string& method = cfg.grouping.method;
        if (method != "manual" && method != "wcorr" &&
            method != "kmeans" && method != "variance") {
            throw ConfigException(
                "ConfigLoader: ssa.grouping.method must be one of "
                "'manual', 'wcorr', 'kmeans', 'variance', got '" + method + "'.");
        }

        if (cfg.grouping.wcorrThreshold <= 0.0 || cfg.grouping.wcorrThreshold > 1.0) {
            throw ConfigException(
                "ConfigLoader: ssa.grouping.wcorr_threshold must be in (0, 1], got "
                + std::to_string(cfg.grouping.wcorrThreshold) + ".");
        }
        if (cfg.grouping.kmeansK < 0) {
            throw ConfigException(
                "ConfigLoader: ssa.grouping.kmeans_k must be >= 0, got "
                + std::to_string(cfg.grouping.kmeansK) + ".");
        }
        if (cfg.grouping.varianceThreshold <= 0.0 || cfg.grouping.varianceThreshold > 1.0) {
            throw ConfigException(
                "ConfigLoader: ssa.grouping.variance_threshold must be in (0, 1], got "
                + std::to_string(cfg.grouping.varianceThreshold) + ".");
        }

        if (g.contains("manual_groups") && g.at("manual_groups").is_object()) {
            for (const auto& [name, indices] : g.at("manual_groups").items()) {
                std::vector<int> idx;
                for (const auto& v : indices) {
                    idx.push_back(v.get<int>());
                }
                cfg.grouping.manualGroups[name] = idx;
            }
        }
    }

    if (j.contains("reconstruction")) {
        const auto& r = j.at("reconstruction");
        cfg.reconstruction.method = getOrDefault<std::string>(r, "method", "diagonal_averaging", false);
        const std::string& rm = cfg.reconstruction.method;
        if (rm != "diagonal_averaging" && rm != "simple") {
            throw ConfigException(
                "ConfigLoader: ssa.reconstruction.method must be "
                "'diagonal_averaging' or 'simple', got '" + rm + "'.");
        }
    }

    cfg.computeWCorr       = getOrDefault<bool>  (j, "corr",              true,  false);
    cfg.svdRank            = getOrDefault<int>   (j, "svd_rank",             40, false);
    cfg.svdOversampling    = getOrDefault<int>   (j, "svd_oversampling",     10, false);
    cfg.svdPowerIter       = getOrDefault<int>   (j, "svd_power_iter",        2, false);
    cfg.wcorrMaxComponents = getOrDefault<int>   (j, "wcorr_max_components", 30, false);
    cfg.significanceLevel  = getOrDefault<double>(j, "significance_level", 0.05, false);
    cfg.forecastTail       = getOrDefault<int>   (j, "forecast_tail",      1461, false);

    if (cfg.significanceLevel <= 0.0 || cfg.significanceLevel >= 1.0) {
        throw ConfigException(
            "ConfigLoader: ssa.significance_level must be in (0, 1), got "
            + std::to_string(cfg.significanceLevel) + ".");
    }
    if (cfg.svdRank < 0) {
        throw ConfigException(
            "ConfigLoader: ssa.svd_rank must be >= 0, got "
            + std::to_string(cfg.svdRank) + ".");
    }
    if (cfg.svdOversampling < 0) {
        throw ConfigException(
            "ConfigLoader: ssa.svd_oversampling must be >= 0, got "
            + std::to_string(cfg.svdOversampling) + ".");
    }
    if (cfg.svdPowerIter < 0) {
        throw ConfigException(
            "ConfigLoader: ssa.svd_power_iter must be >= 0, got "
            + std::to_string(cfg.svdPowerIter) + ".");
    }
    if (cfg.wcorrMaxComponents < 0) {
        throw ConfigException(
            "ConfigLoader: ssa.wcorr_max_components must be >= 0, got "
            + std::to_string(cfg.wcorrMaxComponents) + ".");
    }

    return cfg;
}

// -----------------------------------------------------------------------------
//  Private: _parseDecomposition
// -----------------------------------------------------------------------------

DecompositionConfig ConfigLoader::_parseDecomposition(const nlohmann::json& j)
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
//  Private: _parseSpectral
// -----------------------------------------------------------------------------

SpectralConfig ConfigLoader::_parseSpectral(const nlohmann::json& j)
{
    SpectralConfig cfg;

    cfg.gapFillStrategy  = getOrDefault<std::string>(j, "gap_fill_strategy",  "linear", false);
    cfg.gapFillMaxLength = getOrDefault<int>        (j, "gap_fill_max_length", 0,        false);

    const std::string method = getOrDefault<std::string>(j, "method", "auto", false);
    if (method != "auto" && method != "fft" && method != "lomb_scargle") {
        LOKI_WARNING("ConfigLoader: spectral.method unknown value '"
                     + method + "' -- using 'auto'.");
        cfg.method = "auto";
    } else {
        cfg.method = method;
    }

    if (j.contains("fft")) {
        const auto& f = j.at("fft");
        cfg.fft.windowFunction = getOrDefault<std::string>(f, "window_function", "hann", false);
        const std::vector<std::string> validWindows =
            {"hann", "hamming", "blackman", "flattop", "rectangular"};
        bool windowValid = false;
        for (const auto& w : validWindows) {
            if (cfg.fft.windowFunction == w) { windowValid = true; break; }
        }
        if (!windowValid) {
            LOKI_WARNING("ConfigLoader: spectral.fft.window_function '"
                         + cfg.fft.windowFunction + "' not recognised -- using 'hann'.");
            cfg.fft.windowFunction = "hann";
        }
        cfg.fft.welch         = getOrDefault<bool>  (f, "welch",          false, false);
        cfg.fft.welchSegments = getOrDefault<int>   (f, "welch_segments", 8,     false);
        cfg.fft.welchOverlap  = getOrDefault<double>(f, "welch_overlap",  0.5,   false);
        if (cfg.fft.welchSegments < 2) {
            throw ConfigException(
                "ConfigLoader: spectral.fft.welch_segments must be >= 2, got "
                + std::to_string(cfg.fft.welchSegments) + ".");
        }
        if (cfg.fft.welchOverlap < 0.0 || cfg.fft.welchOverlap >= 1.0) {
            throw ConfigException(
                "ConfigLoader: spectral.fft.welch_overlap must be in [0, 1), got "
                + std::to_string(cfg.fft.welchOverlap) + ".");
        }
    }

    if (j.contains("lomb_scargle")) {
        const auto& ls = j.at("lomb_scargle");
        cfg.lombScargle.oversampling = getOrDefault<double>(ls, "oversampling",  4.0,   false);
        cfg.lombScargle.fastNfft     = getOrDefault<bool>  (ls, "fast_nfft",     false, false);
        cfg.lombScargle.fapThreshold = getOrDefault<double>(ls, "fap_threshold", 0.01,  false);
        if (cfg.lombScargle.oversampling < 1.0) {
            throw ConfigException(
                "ConfigLoader: spectral.lomb_scargle.oversampling must be >= 1.0, got "
                + std::to_string(cfg.lombScargle.oversampling) + ".");
        }
        if (cfg.lombScargle.fapThreshold <= 0.0 || cfg.lombScargle.fapThreshold >= 1.0) {
            throw ConfigException(
                "ConfigLoader: spectral.lomb_scargle.fap_threshold must be in (0, 1), got "
                + std::to_string(cfg.lombScargle.fapThreshold) + ".");
        }
    }

    if (j.contains("spectrogram")) {
        const auto& sg = j.at("spectrogram");
        cfg.spectrogram.enabled        = getOrDefault<bool>  (sg, "enabled",          false, false);
        cfg.spectrogram.windowLength   = getOrDefault<int>   (sg, "window_length",    1461,  false);
        cfg.spectrogram.overlap        = getOrDefault<double>(sg, "overlap",          0.5,   false);
        cfg.spectrogram.focusPeriodMin = getOrDefault<double>(sg, "focus_period_min", 0.0,   false);
        cfg.spectrogram.focusPeriodMax = getOrDefault<double>(sg, "focus_period_max", 0.0,   false);
        if (cfg.spectrogram.windowLength < 4) {
            throw ConfigException(
                "ConfigLoader: spectral.spectrogram.window_length must be >= 4, got "
                + std::to_string(cfg.spectrogram.windowLength) + ".");
        }
        if (cfg.spectrogram.overlap < 0.0 || cfg.spectrogram.overlap >= 1.0) {
            throw ConfigException(
                "ConfigLoader: spectral.spectrogram.overlap must be in [0, 1), got "
                + std::to_string(cfg.spectrogram.overlap) + ".");
        }
        if (cfg.spectrogram.focusPeriodMax > 0.0 &&
            cfg.spectrogram.focusPeriodMax <= cfg.spectrogram.focusPeriodMin) {
            throw ConfigException(
                "ConfigLoader: spectral.spectrogram.focus_period_max must be > "
                "focus_period_min when both are non-zero.");
        }
    }

    if (j.contains("peaks")) {
        const auto& pk = j.at("peaks");
        cfg.peaks.topN          = getOrDefault<int>   (pk, "top_n",           10,  false);
        cfg.peaks.minPeriodDays = getOrDefault<double>(pk, "min_period_days",  0.0, false);
        cfg.peaks.maxPeriodDays = getOrDefault<double>(pk, "max_period_days",  0.0, false);
        if (cfg.peaks.topN < 1) {
            throw ConfigException(
                "ConfigLoader: spectral.peaks.top_n must be >= 1, got "
                + std::to_string(cfg.peaks.topN) + ".");
        }
        if (cfg.peaks.maxPeriodDays > 0.0 &&
            cfg.peaks.maxPeriodDays <= cfg.peaks.minPeriodDays) {
            throw ConfigException(
                "ConfigLoader: spectral.peaks.max_period_days must be > min_period_days "
                "when both are non-zero.");
        }
    }

    cfg.significanceLevel = getOrDefault<double>(j, "significance_level", 0.05, false);
    if (cfg.significanceLevel <= 0.0 || cfg.significanceLevel >= 1.0) {
        throw ConfigException(
            "ConfigLoader: spectral.significance_level must be in (0, 1), got "
            + std::to_string(cfg.significanceLevel) + ".");
    }

    return cfg;
}

// -----------------------------------------------------------------------------
//  Private: _parseKalman
// -----------------------------------------------------------------------------

KalmanConfig ConfigLoader::_parseKalman(const nlohmann::json& j)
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
//  Private: _parseQc
// -----------------------------------------------------------------------------

QcConfig ConfigLoader::_parseQc(const nlohmann::json& j)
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
//  Private: _parseClustering
// -----------------------------------------------------------------------------

ClusteringConfig ConfigLoader::_parseClustering(const nlohmann::json& j)
{
    ClusteringConfig cfg;

    cfg.method           = getOrDefault<std::string>(j, "method",             "kmeans", false);
    cfg.gapFillStrategy  = getOrDefault<std::string>(j, "gap_fill_strategy",  "linear", false);
    cfg.gapFillMaxLength = getOrDefault<int>        (j, "gap_fill_max_length", 0,        false);
    cfg.significanceLevel= getOrDefault<double>     (j, "significance_level",  0.05,    false);

    if (cfg.method != "kmeans" && cfg.method != "dbscan") {
        throw ConfigException(
            "ConfigLoader: clustering.method '" + cfg.method
            + "' not recognised. Valid: kmeans, dbscan.");
    }
    if (cfg.significanceLevel <= 0.0 || cfg.significanceLevel >= 1.0) {
        throw ConfigException(
            "ConfigLoader: clustering.significance_level must be in (0, 1), got "
            + std::to_string(cfg.significanceLevel) + ".");
    }

    // ---- features sub-section -----------------------------------------------
    if (j.contains("features")) {
        const auto& f = j.at("features");
        cfg.features.value            = getOrDefault<bool>(f, "value",            true,  false);
        cfg.features.derivative       = getOrDefault<bool>(f, "derivative",       false, false);
        cfg.features.absDerivative    = getOrDefault<bool>(f, "abs_derivative",   false, false);
        cfg.features.secondDerivative = getOrDefault<bool>(f, "second_derivative",false, false);
        cfg.features.slope            = getOrDefault<bool>(f, "slope",            false, false);
        cfg.features.slopeWindow      = getOrDefault<int> (f, "slope_window",     15,    false);

        if (cfg.features.slopeWindow < 2) {
            throw ConfigException(
                "ConfigLoader: clustering.features.slope_window must be >= 2, got "
                + std::to_string(cfg.features.slopeWindow) + ".");
        }

        if (!cfg.features.value && !cfg.features.derivative
            && !cfg.features.absDerivative && !cfg.features.secondDerivative
            && !cfg.features.slope) {
            LOKI_WARNING("ConfigLoader: no clustering features enabled -- "
                         "defaulting to value=true.");
            cfg.features.value = true;
        }
    }

    // ---- kmeans sub-section -------------------------------------------------
    if (j.contains("kmeans")) {
        const auto& km = j.at("kmeans");

        cfg.kmeans.k       = getOrDefault<int>        (km, "k",        0,          false);
        cfg.kmeans.kMin    = getOrDefault<int>        (km, "k_min",    2,          false);
        cfg.kmeans.kMax    = getOrDefault<int>        (km, "k_max",    10,         false);
        cfg.kmeans.maxIter = getOrDefault<int>        (km, "max_iter", 300,        false);
        cfg.kmeans.nInit   = getOrDefault<int>        (km, "n_init",   10,         false);
        cfg.kmeans.tol     = getOrDefault<double>     (km, "tol",      1.0e-4,     false);
        cfg.kmeans.init    = getOrDefault<std::string>(km, "init",     "kmeans++", false);

        if (km.contains("labels")) {
            cfg.kmeans.labels = km.at("labels").get<std::vector<std::string>>();
        }

        if (cfg.kmeans.k < 0) {
            throw ConfigException(
                "ConfigLoader: clustering.kmeans.k must be >= 0, got "
                + std::to_string(cfg.kmeans.k) + ".");
        }
        if (cfg.kmeans.kMin < 2) {
            throw ConfigException(
                "ConfigLoader: clustering.kmeans.k_min must be >= 2, got "
                + std::to_string(cfg.kmeans.kMin) + ".");
        }
        if (cfg.kmeans.kMax < cfg.kmeans.kMin) {
            throw ConfigException(
                "ConfigLoader: clustering.kmeans.k_max must be >= k_min.");
        }
        if (cfg.kmeans.maxIter < 1) {
            throw ConfigException(
                "ConfigLoader: clustering.kmeans.max_iter must be >= 1, got "
                + std::to_string(cfg.kmeans.maxIter) + ".");
        }
        if (cfg.kmeans.nInit < 1) {
            throw ConfigException(
                "ConfigLoader: clustering.kmeans.n_init must be >= 1, got "
                + std::to_string(cfg.kmeans.nInit) + ".");
        }
        if (cfg.kmeans.init != "kmeans++" && cfg.kmeans.init != "random") {
            throw ConfigException(
                "ConfigLoader: clustering.kmeans.init must be 'kmeans++' or 'random', got '"
                + cfg.kmeans.init + "'.");
        }
    }

    // ---- dbscan sub-section -------------------------------------------------
    if (j.contains("dbscan")) {
        const auto& db = j.at("dbscan");

        cfg.dbscan.eps    = getOrDefault<double>     (db, "eps",     0.0,         false);
        cfg.dbscan.minPts = getOrDefault<int>        (db, "min_pts", 5,           false);
        cfg.dbscan.metric = getOrDefault<std::string>(db, "metric",  "euclidean", false);

        if (cfg.dbscan.eps < 0.0) {
            throw ConfigException(
                "ConfigLoader: clustering.dbscan.eps must be >= 0, got "
                + std::to_string(cfg.dbscan.eps) + ".");
        }
        if (cfg.dbscan.minPts < 2) {
            throw ConfigException(
                "ConfigLoader: clustering.dbscan.min_pts must be >= 2, got "
                + std::to_string(cfg.dbscan.minPts) + ".");
        }
        if (cfg.dbscan.metric != "euclidean" && cfg.dbscan.metric != "manhattan") {
            throw ConfigException(
                "ConfigLoader: clustering.dbscan.metric must be 'euclidean' or "
                "'manhattan', got '" + cfg.dbscan.metric + "'.");
        }
    }

    // ---- outlier sub-section ------------------------------------------------
    if (j.contains("outlier")) {
        const auto& o = j.at("outlier");
        cfg.outlier.enabled = getOrDefault<bool>(o, "enabled", false, false);
    }

    return cfg;
}

// -----------------------------------------------------------------------------
//  Private: _parseSimulate
// -----------------------------------------------------------------------------

SimulateConfig ConfigLoader::_parseSimulate(const nlohmann::json& j)
{
    SimulateConfig cfg;

    cfg.mode             = getOrDefault<std::string>(j, "mode",               "synthetic", false);
    cfg.model            = getOrDefault<std::string>(j, "model",              "arima",     false);
    cfg.n                = getOrDefault<int>        (j, "n",                  1000,        false);
    cfg.seed             = getOrDefault<uint64_t>   (j, "seed",               uint64_t{42},false);
    cfg.nSimulations     = getOrDefault<int>        (j, "n_simulations",      100,         false);
    cfg.gapFillStrategy  = getOrDefault<std::string>(j, "gap_fill_strategy",  "linear",    false);
    cfg.gapFillMaxLength = getOrDefault<int>        (j, "gap_fill_max_length",0,           false);
    cfg.bootstrapMethod  = getOrDefault<std::string>(j, "bootstrap_method",   "block",     false);
    cfg.confidenceLevel  = getOrDefault<double>     (j, "confidence_level",   0.95,        false);
    cfg.significanceLevel= getOrDefault<double>     (j, "significance_level", 0.05,        false);

    if (cfg.mode != "synthetic" && cfg.mode != "bootstrap") {
        throw ConfigException(
            "ConfigLoader: simulate.mode '" + cfg.mode
            + "' not recognised. Valid: synthetic, bootstrap.");
    }
    if (cfg.model != "arima" && cfg.model != "ar" && cfg.model != "kalman") {
        throw ConfigException(
            "ConfigLoader: simulate.model '" + cfg.model
            + "' not recognised. Valid: arima, ar, kalman.");
    }
    if (cfg.n < 1) {
        throw ConfigException(
            "ConfigLoader: simulate.n must be >= 1, got " + std::to_string(cfg.n) + ".");
    }
    if (cfg.nSimulations < 1) {
        throw ConfigException(
            "ConfigLoader: simulate.n_simulations must be >= 1, got "
            + std::to_string(cfg.nSimulations) + ".");
    }
    if (cfg.bootstrapMethod != "percentile"
        && cfg.bootstrapMethod != "bca"
        && cfg.bootstrapMethod != "block")
    {
        throw ConfigException(
            "ConfigLoader: simulate.bootstrap_method '" + cfg.bootstrapMethod
            + "' not recognised. Valid: percentile, bca, block.");
    }
    if (cfg.confidenceLevel <= 0.0 || cfg.confidenceLevel >= 1.0) {
        throw ConfigException(
            "ConfigLoader: simulate.confidence_level must be in (0, 1), got "
            + std::to_string(cfg.confidenceLevel) + ".");
    }

    // ---- arima sub-section --------------------------------------------------
    if (j.contains("arima")) {
        const auto& a = j.at("arima");
        cfg.arima.p     = getOrDefault<int>   (a, "p",     1,   false);
        cfg.arima.d     = getOrDefault<int>   (a, "d",     0,   false);
        cfg.arima.q     = getOrDefault<int>   (a, "q",     0,   false);
        cfg.arima.sigma = getOrDefault<double>(a, "sigma", 1.0, false);

        if (cfg.arima.p < 0)
            throw ConfigException("ConfigLoader: simulate.arima.p must be >= 0.");
        if (cfg.arima.d < 0)
            throw ConfigException("ConfigLoader: simulate.arima.d must be >= 0.");
        if (cfg.arima.q < 0)
            throw ConfigException("ConfigLoader: simulate.arima.q must be >= 0.");
        if (cfg.arima.sigma <= 0.0)
            throw ConfigException("ConfigLoader: simulate.arima.sigma must be > 0, got "
                                  + std::to_string(cfg.arima.sigma) + ".");
    }

    // ---- kalman sub-section -------------------------------------------------
    if (j.contains("kalman")) {
        const auto& k = j.at("kalman");
        cfg.kalman.model = getOrDefault<std::string>(k, "model", "local_level", false);
        cfg.kalman.Q     = getOrDefault<double>     (k, "Q",     0.001,         false);
        cfg.kalman.R     = getOrDefault<double>     (k, "R",     0.01,          false);

        if (cfg.kalman.model != "local_level"
            && cfg.kalman.model != "local_trend"
            && cfg.kalman.model != "constant_velocity")
        {
            throw ConfigException(
                "ConfigLoader: simulate.kalman.model '" + cfg.kalman.model
                + "' not recognised. Valid: local_level, local_trend, constant_velocity.");
        }
        if (cfg.kalman.Q <= 0.0)
            throw ConfigException("ConfigLoader: simulate.kalman.Q must be > 0, got "
                                  + std::to_string(cfg.kalman.Q) + ".");
        if (cfg.kalman.R <= 0.0)
            throw ConfigException("ConfigLoader: simulate.kalman.R must be > 0, got "
                                  + std::to_string(cfg.kalman.R) + ".");
    }

    // ---- inject_outliers sub-section ----------------------------------------
    if (j.contains("inject_outliers")) {
        const auto& io = j.at("inject_outliers");
        cfg.injectOutliers.enabled   = getOrDefault<bool>  (io, "enabled",   false, false);
        cfg.injectOutliers.fraction  = getOrDefault<double>(io, "fraction",  0.01,  false);
        cfg.injectOutliers.magnitude = getOrDefault<double>(io, "magnitude", 5.0,   false);

        if (cfg.injectOutliers.fraction < 0.0 || cfg.injectOutliers.fraction > 1.0)
            throw ConfigException(
                "ConfigLoader: simulate.inject_outliers.fraction must be in [0, 1], got "
                + std::to_string(cfg.injectOutliers.fraction) + ".");
    }

    // ---- inject_gaps sub-section --------------------------------------------
    if (j.contains("inject_gaps")) {
        const auto& ig = j.at("inject_gaps");
        cfg.injectGaps.enabled   = getOrDefault<bool>(ig, "enabled",    false, false);
        cfg.injectGaps.nGaps     = getOrDefault<int> (ig, "n_gaps",     5,     false);
        cfg.injectGaps.maxLength = getOrDefault<int> (ig, "max_length", 10,    false);

        if (cfg.injectGaps.nGaps < 0)
            throw ConfigException("ConfigLoader: simulate.inject_gaps.n_gaps must be >= 0.");
        if (cfg.injectGaps.maxLength < 1)
            throw ConfigException(
                "ConfigLoader: simulate.inject_gaps.max_length must be >= 1, got "
                + std::to_string(cfg.injectGaps.maxLength) + ".");
    }

    // ---- inject_shifts sub-section ------------------------------------------
    if (j.contains("inject_shifts")) {
        const auto& is = j.at("inject_shifts");
        cfg.injectShifts.enabled   = getOrDefault<bool>  (is, "enabled",   false, false);
        cfg.injectShifts.nShifts   = getOrDefault<int>   (is, "n_shifts",  2,     false);
        cfg.injectShifts.magnitude = getOrDefault<double>(is, "magnitude", 1.0,   false);

        if (cfg.injectShifts.nShifts < 0)
            throw ConfigException("ConfigLoader: simulate.inject_shifts.n_shifts must be >= 0.");
    }

    return cfg;
}

// -----------------------------------------------------------------------------
//  Private: _parseEvt
// -----------------------------------------------------------------------------

EvtConfig ConfigLoader::_parseEvt(const nlohmann::json& j)
{
    EvtConfig cfg;

    cfg.method            = getOrDefault<std::string>(j, "method",             "pot",    false);
    cfg.timeUnit          = getOrDefault<std::string>(j, "time_unit",          "hours",  false);
    cfg.confidenceLevel   = getOrDefault<double>     (j, "confidence_level",   0.95,     false);
    cfg.significanceLevel = getOrDefault<double>     (j, "significance_level", 0.05,     false);
    cfg.gapFillStrategy   = getOrDefault<std::string>(j, "gap_fill_strategy",  "linear", false);
    cfg.gapFillMaxLength  = getOrDefault<int>        (j, "gap_fill_max_length",0,        false);

    if (j.contains("return_periods"))
        cfg.returnPeriods = j.at("return_periods").get<std::vector<double>>();

    if (cfg.method != "pot" && cfg.method != "block_maxima" && cfg.method != "both") {
        throw ConfigException(
            "ConfigLoader: evt.method '" + cfg.method
            + "' not recognised. Valid: pot, block_maxima, both.");
    }
    if (cfg.timeUnit != "seconds" && cfg.timeUnit != "minutes"
        && cfg.timeUnit != "hours" && cfg.timeUnit != "days"
        && cfg.timeUnit != "years")
    {
        throw ConfigException(
            "ConfigLoader: evt.time_unit '" + cfg.timeUnit
            + "' not recognised. Valid: seconds, minutes, hours, days, years.");
    }
    if (cfg.confidenceLevel <= 0.0 || cfg.confidenceLevel >= 1.0) {
        throw ConfigException(
            "ConfigLoader: evt.confidence_level must be in (0, 1), got "
            + std::to_string(cfg.confidenceLevel) + ".");
    }
    if (cfg.returnPeriods.empty()) {
        throw ConfigException(
            "ConfigLoader: evt.return_periods must not be empty.");
    }

    // ---- deseasonalization sub-section --------------------------------------
    if (j.contains("deseasonalization")) {
        const auto& ds = j.at("deseasonalization");
        cfg.deseasonalization.enabled            = getOrDefault<bool>       (ds, "enabled",               false,         false);
        cfg.deseasonalization.strategy           = getOrDefault<std::string>(ds, "strategy",              "median_year", false);
        cfg.deseasonalization.maWindowSize       = getOrDefault<int>        (ds, "ma_window_size",        1461,          false);
        cfg.deseasonalization.medianYearMinYears = getOrDefault<int>        (ds, "median_year_min_years", 5,             false);

        if (cfg.deseasonalization.strategy != "none"
            && cfg.deseasonalization.strategy != "moving_average"
            && cfg.deseasonalization.strategy != "median_year")
        {
            throw ConfigException(
                "ConfigLoader: evt.deseasonalization.strategy '"
                + cfg.deseasonalization.strategy
                + "' not recognised. Valid: none, moving_average, median_year.");
        }
        if (cfg.deseasonalization.maWindowSize < 3) {
            throw ConfigException(
                "ConfigLoader: evt.deseasonalization.ma_window_size must be >= 3, got "
                + std::to_string(cfg.deseasonalization.maWindowSize) + ".");
        }
        if (cfg.deseasonalization.medianYearMinYears < 1) {
            throw ConfigException(
                "ConfigLoader: evt.deseasonalization.median_year_min_years must be >= 1, got "
                + std::to_string(cfg.deseasonalization.medianYearMinYears) + ".");
        }
    }

    // ---- threshold sub-section ----------------------------------------------
    if (j.contains("threshold")) {
        const auto& t = j.at("threshold");
        cfg.threshold.autoSelect     = getOrDefault<bool>       (t, "auto",            true,          false);
        cfg.threshold.method         = getOrDefault<std::string>(t, "method",          "mean_excess", false);
        cfg.threshold.value          = getOrDefault<double>     (t, "value",           0.0,           false);
        cfg.threshold.minExceedances = getOrDefault<int>        (t, "min_exceedances", 30,            false);
        cfg.threshold.nCandidates    = getOrDefault<int>        (t, "n_candidates",    50,            false);

        if (cfg.threshold.minExceedances < 5) {
            throw ConfigException(
                "ConfigLoader: evt.threshold.min_exceedances must be >= 5, got "
                + std::to_string(cfg.threshold.minExceedances) + ".");
        }
    }

    // ---- ci sub-section -----------------------------------------------------
    if (j.contains("ci")) {
        const auto& c = j.at("ci");
        cfg.ci.enabled                 = getOrDefault<bool>       (c, "enabled",                   true,                 false);
        cfg.ci.method                  = getOrDefault<std::string>(c, "method",                    "profile_likelihood", false);
        cfg.ci.nBootstrap              = getOrDefault<int>        (c, "n_bootstrap",               1000,                 false);
        cfg.ci.maxExceedancesBootstrap = getOrDefault<int>        (c, "max_exceedances_bootstrap", 10000,                false);

        if (cfg.ci.method != "profile_likelihood"
            && cfg.ci.method != "delta"
            && cfg.ci.method != "bootstrap")
        {
            throw ConfigException(
                "ConfigLoader: evt.ci.method '" + cfg.ci.method
                + "' not recognised. Valid: profile_likelihood, delta, bootstrap.");
        }
        if (cfg.ci.nBootstrap < 1) {
            throw ConfigException(
                "ConfigLoader: evt.ci.n_bootstrap must be >= 1, got "
                + std::to_string(cfg.ci.nBootstrap) + ".");
        }
    }

    // ---- block_maxima sub-section -------------------------------------------
    if (j.contains("block_maxima")) {
        const auto& bm = j.at("block_maxima");
        cfg.blockMaxima.blockSize = getOrDefault<int>(bm, "block_size", 1461, false);
        if (cfg.blockMaxima.blockSize < 2) {
            throw ConfigException(
                "ConfigLoader: evt.block_maxima.block_size must be >= 2, got "
                + std::to_string(cfg.blockMaxima.blockSize) + ".");
        }
    }

    return cfg;
}

// -----------------------------------------------------------------------------
//  Private: _parseKriging
// -----------------------------------------------------------------------------
 
KrigingConfig ConfigLoader::_parseKriging(const nlohmann::json& j)
{
    KrigingConfig cfg;
 
    cfg.mode             = getOrDefault<std::string>(j, "mode",              "temporal", false);
    cfg.method           = getOrDefault<std::string>(j, "method",            "ordinary", false);
    cfg.gapFillStrategy  = getOrDefault<std::string>(j, "gap_fill_strategy", "linear",   false);
    cfg.gapFillMaxLength = getOrDefault<int>        (j, "gap_fill_max_length", 0,         false);
    cfg.knownMean        = getOrDefault<double>     (j, "known_mean",        0.0,         false);
    cfg.trendDegree      = getOrDefault<int>        (j, "trend_degree",      1,           false);
    cfg.crossValidate    = getOrDefault<bool>       (j, "cross_validate",    true,        false);
    cfg.confidenceLevel  = getOrDefault<double>     (j, "confidence_level",  0.95,        false);
    cfg.significanceLevel= getOrDefault<double>     (j, "significance_level",0.05,        false);
 
    // Validate mode
    if (cfg.mode != "temporal" && cfg.mode != "spatial" && cfg.mode != "space_time") {
        throw ConfigException(
            "ConfigLoader: kriging.mode '" + cfg.mode
            + "' not recognised. Valid: temporal, spatial (placeholder), "
            "space_time (placeholder).");
    }
 
    // Validate method
    if (cfg.method != "simple" && cfg.method != "ordinary" && cfg.method != "universal") {
        throw ConfigException(
            "ConfigLoader: kriging.method '" + cfg.method
            + "' not recognised. Valid: simple, ordinary, universal.");
    }
 
    if (cfg.confidenceLevel <= 0.0 || cfg.confidenceLevel >= 1.0) {
        throw ConfigException(
            "ConfigLoader: kriging.confidence_level must be in (0, 1), got "
            + std::to_string(cfg.confidenceLevel) + ".");
    }
 
    if (cfg.trendDegree < 1 || cfg.trendDegree > 5) {
        throw ConfigException(
            "ConfigLoader: kriging.trend_degree must be in [1, 5], got "
            + std::to_string(cfg.trendDegree) + ".");
    }
 
    // ---- variogram sub-section ----------------------------------------------
    if (j.contains("variogram")) {
        const auto& v = j.at("variogram");
        cfg.variogram.model    = getOrDefault<std::string>(v, "model",     "spherical", false);
        cfg.variogram.nLagBins = getOrDefault<int>        (v, "n_lag_bins", 20,          false);
        cfg.variogram.maxLag   = getOrDefault<double>     (v, "max_lag",    0.0,          false);
        cfg.variogram.nugget   = getOrDefault<double>     (v, "nugget",     0.0,          false);
        cfg.variogram.sill     = getOrDefault<double>     (v, "sill",       0.0,          false);
        cfg.variogram.range    = getOrDefault<double>     (v, "range",      0.0,          false);
 
        if (cfg.variogram.model != "spherical"   &&
            cfg.variogram.model != "exponential" &&
            cfg.variogram.model != "gaussian"    &&
            cfg.variogram.model != "power"       &&
            cfg.variogram.model != "nugget")
        {
            throw ConfigException(
                "ConfigLoader: kriging.variogram.model '" + cfg.variogram.model
                + "' not recognised. Valid: spherical, exponential, gaussian, "
                "power, nugget.");
        }
 
        if (cfg.variogram.nLagBins < 3) {
            throw ConfigException(
                "ConfigLoader: kriging.variogram.n_lag_bins must be >= 3, got "
                + std::to_string(cfg.variogram.nLagBins) + ".");
        }
    }
 
    // ---- prediction sub-section ---------------------------------------------
    if (j.contains("prediction")) {
        const auto& p = j.at("prediction");
        cfg.prediction.enabled      = getOrDefault<bool>  (p, "enabled",       false, false);
        cfg.prediction.horizonDays  = getOrDefault<double>(p, "horizon_days",   0.0,   false);
        cfg.prediction.nSteps       = getOrDefault<int>   (p, "n_steps",        10,    false);
 
        if (p.contains("target_mjd") && p.at("target_mjd").is_array()) {
            cfg.prediction.targetMjd =
                p.at("target_mjd").get<std::vector<double>>();
        }
 
        if (cfg.prediction.nSteps < 1) {
            throw ConfigException(
                "ConfigLoader: kriging.prediction.n_steps must be >= 1, got "
                + std::to_string(cfg.prediction.nSteps) + ".");
        }
    }
 
    // ---- stations sub-section (spatial placeholder) -------------------------
    if (j.contains("stations") && j.at("stations").is_array()) {
        for (const auto& s : j.at("stations")) {
            KrigingSpatialStation st;
            st.file = getOrDefault<std::string>(s, "file", "", false);
            st.x    = getOrDefault<double>     (s, "x",    0.0, false);
            st.y    = getOrDefault<double>     (s, "y",    0.0, false);
            cfg.stations.push_back(st);
        }
    }
 
    return cfg;
}

SplineConfig ConfigLoader::_parseSpline(const nlohmann::json& j)
{
    SplineConfig cfg;

    cfg.method            = getOrDefault<std::string>(j, "method",             "bspline", false);
    cfg.gapFillStrategy   = getOrDefault<std::string>(j, "gap_fill_strategy",  "linear",  false);
    cfg.gapFillMaxLength  = getOrDefault<int>        (j, "gap_fill_max_length", 0,         false);
    cfg.confidenceLevel   = getOrDefault<double>     (j, "confidence_level",   0.95,       false);
    cfg.significanceLevel = getOrDefault<double>     (j, "significance_level", 0.05,       false);

    if (cfg.method != "bspline" && cfg.method != "nurbs") {
        throw ConfigException(
            "ConfigLoader: spline.method '" + cfg.method
            + "' not recognised. Valid: bspline, nurbs (placeholder).");
    }
    if (cfg.confidenceLevel <= 0.0 || cfg.confidenceLevel >= 1.0) {
        throw ConfigException(
            "ConfigLoader: spline.confidence_level must be in (0, 1), got "
            + std::to_string(cfg.confidenceLevel) + ".");
    }

    // ---- bspline sub-section ------------------------------------------------
    if (j.contains("bspline")) {
        const auto& b = j.at("bspline");

        cfg.bspline.degree         = getOrDefault<int>        (b, "degree",          3,              false);
        cfg.bspline.fitMode        = getOrDefault<std::string>(b, "fit_mode",         "approximation",false);
        cfg.bspline.nControlPoints = getOrDefault<int>        (b, "n_control_points", 0,              false);
        cfg.bspline.nControlMin    = getOrDefault<int>        (b, "n_control_min",    5,              false);
        cfg.bspline.nControlMax    = getOrDefault<int>        (b, "n_control_max",    0,              false);
        cfg.bspline.knotPlacement  = getOrDefault<std::string>(b, "knot_placement",  "uniform",       false);
        cfg.bspline.cvFolds        = getOrDefault<int>        (b, "cv_folds",         5,              false);
        cfg.bspline.exactInterpolationMaxN =
            getOrDefault<int>(b, "exact_interpolation_max_n", 2000, false);

        if (cfg.bspline.degree < 1 || cfg.bspline.degree > 5) {
            throw ConfigException(
                "ConfigLoader: spline.bspline.degree must be in [1, 5], got "
                + std::to_string(cfg.bspline.degree) + ".");
        }
        if (cfg.bspline.fitMode != "approximation" &&
            cfg.bspline.fitMode != "exact_interpolation") {
            throw ConfigException(
                "ConfigLoader: spline.bspline.fit_mode '" + cfg.bspline.fitMode
                + "' not recognised. Valid: approximation, exact_interpolation.");
        }
        if (cfg.bspline.knotPlacement != "uniform" &&
            cfg.bspline.knotPlacement != "chord_length") {
            throw ConfigException(
                "ConfigLoader: spline.bspline.knot_placement '" + cfg.bspline.knotPlacement
                + "' not recognised. Valid: uniform, chord_length.");
        }
        if (cfg.bspline.nControlPoints < 0) {
            throw ConfigException(
                "ConfigLoader: spline.bspline.n_control_points must be >= 0 "
                "(0 = auto), got " + std::to_string(cfg.bspline.nControlPoints) + ".");
        }
        if (cfg.bspline.cvFolds < 2) {
            throw ConfigException(
                "ConfigLoader: spline.bspline.cv_folds must be >= 2, got "
                + std::to_string(cfg.bspline.cvFolds) + ".");
        }
        if (cfg.bspline.exactInterpolationMaxN < 2) {
            throw ConfigException(
                "ConfigLoader: spline.bspline.exact_interpolation_max_n must be >= 2, got "
                + std::to_string(cfg.bspline.exactInterpolationMaxN) + ".");
        }
    }

    // ---- nurbs sub-section (placeholder) ------------------------------------
    if (j.contains("nurbs")) {
        const auto& n = j.at("nurbs");
        cfg.nurbs.degree = getOrDefault<int>(n, "degree", 3, false);
    }

    return cfg;
}

// =============================================================================
//  Append to configLoader.cpp (inside namespace loki { ... } block)
//  Also add:
//    static SpatialConfig _parseSpatial(const nlohmann::json& j);
//  to ConfigLoader class declaration in configLoader.hpp.
//  Also add in load():
//    cfg.spatial = _parseSpatial(j.value("spatial", json::object()));
// =============================================================================

SpatialConfig ConfigLoader::_parseSpatial(const nlohmann::json& j)
{
    SpatialConfig cfg;

    cfg.method          = getOrDefault<std::string>(j, "method",           "kriging", false);
    cfg.crossValidate   = getOrDefault<bool>       (j, "cross_validate",   true,      false);
    cfg.confidenceLevel = getOrDefault<double>     (j, "confidence_level", 0.95,      false);

    const std::vector<std::string> validMethods = {
        "kriging", "idw", "rbf", "natural_neighbor", "bspline_surface", "nurbs"
    };
    bool methodOk = false;
    for (const auto& m : validMethods) if (m == cfg.method) { methodOk = true; break; }
    if (!methodOk) {
        throw ConfigException(
            "ConfigLoader: spatial.method '" + cfg.method
            + "' not recognised. Valid: kriging, idw, rbf, "
              "natural_neighbor, bspline_surface, nurbs (placeholder).");
    }
    if (cfg.confidenceLevel <= 0.0 || cfg.confidenceLevel >= 1.0) {
        throw ConfigException(
            "ConfigLoader: spatial.confidence_level must be in (0, 1), got "
            + std::to_string(cfg.confidenceLevel) + ".");
    }

    // ---- grid sub-section ---------------------------------------------------
    if (j.contains("grid")) {
        const auto& g = j.at("grid");
        cfg.grid.resolutionX = getOrDefault<double>(g, "resolution_x", 0.0, false);
        cfg.grid.resolutionY = getOrDefault<double>(g, "resolution_y", 0.0, false);
        cfg.grid.xMin        = getOrDefault<double>(g, "x_min",        0.0, false);
        cfg.grid.xMax        = getOrDefault<double>(g, "x_max",        0.0, false);
        cfg.grid.yMin        = getOrDefault<double>(g, "y_min",        0.0, false);
        cfg.grid.yMax        = getOrDefault<double>(g, "y_max",        0.0, false);

        if (cfg.grid.resolutionX < 0.0 || cfg.grid.resolutionY < 0.0) {
            throw ConfigException(
                "ConfigLoader: spatial.grid resolution must be >= 0 (0 = auto).");
        }
    }

    // ---- kriging sub-section ------------------------------------------------
    if (j.contains("kriging")) {
        const auto& k = j.at("kriging");
        cfg.kriging.method      = getOrDefault<std::string>(k, "method",       "ordinary", false);
        cfg.kriging.knownMean   = getOrDefault<double>     (k, "known_mean",   0.0,        false);
        cfg.kriging.trendDegree = getOrDefault<int>        (k, "trend_degree", 1,          false);

        if (cfg.kriging.method != "simple" &&
            cfg.kriging.method != "ordinary" &&
            cfg.kriging.method != "universal") {
            throw ConfigException(
                "ConfigLoader: spatial.kriging.method '" + cfg.kriging.method
                + "' not recognised. Valid: simple, ordinary, universal.");
        }
        if (cfg.kriging.trendDegree < 1 || cfg.kriging.trendDegree > 2) {
            throw ConfigException(
                "ConfigLoader: spatial.kriging.trend_degree must be 1 or 2, got "
                + std::to_string(cfg.kriging.trendDegree) + ".");
        }

        // variogram sub-section
        if (k.contains("variogram")) {
            const auto& v = k.at("variogram");
            cfg.kriging.variogram.model    = getOrDefault<std::string>(v, "model",     "spherical", false);
            cfg.kriging.variogram.nLagBins = getOrDefault<int>        (v, "n_lag_bins", 20,         false);
            cfg.kriging.variogram.maxLag   = getOrDefault<double>     (v, "max_lag",    0.0,        false);
            cfg.kriging.variogram.nugget   = getOrDefault<double>     (v, "nugget",     0.0,        false);
            cfg.kriging.variogram.sill     = getOrDefault<double>     (v, "sill",       0.0,        false);
            cfg.kriging.variogram.range    = getOrDefault<double>     (v, "range",      0.0,        false);

            if (cfg.kriging.variogram.nLagBins < 3) {
                throw ConfigException(
                    "ConfigLoader: spatial.kriging.variogram.n_lag_bins must be >= 3.");
            }
        }
    }

    // ---- idw sub-section ----------------------------------------------------
    if (j.contains("idw")) {
        const auto& idw = j.at("idw");
        cfg.idw.power = getOrDefault<double>(idw, "power", 2.0, false);
        if (cfg.idw.power <= 0.0) {
            throw ConfigException(
                "ConfigLoader: spatial.idw.power must be > 0, got "
                + std::to_string(cfg.idw.power) + ".");
        }
    }

    // ---- rbf sub-section ----------------------------------------------------
    if (j.contains("rbf")) {
        const auto& r = j.at("rbf");
        cfg.rbf.kernel  = getOrDefault<std::string>(r, "kernel",  "thin_plate_spline", false);
        cfg.rbf.epsilon = getOrDefault<double>     (r, "epsilon", 0.0,                 false);

        const std::vector<std::string> validKernels = {
            "multiquadric", "inverse_multiquadric", "gaussian",
            "thin_plate_spline", "cubic"
        };
        bool kernelOk = false;
        for (const auto& kn : validKernels) {
            if (kn == cfg.rbf.kernel) { kernelOk = true; break; }
        }
        if (!kernelOk) {
            throw ConfigException(
                "ConfigLoader: spatial.rbf.kernel '" + cfg.rbf.kernel
                + "' not recognised. Valid: multiquadric, inverse_multiquadric, "
                  "gaussian, thin_plate_spline, cubic.");
        }
        if (cfg.rbf.epsilon < 0.0) {
            throw ConfigException(
                "ConfigLoader: spatial.rbf.epsilon must be >= 0 (0 = auto).");
        }
    }

    // ---- bspline_surface sub-section ----------------------------------------
    if (j.contains("bspline_surface")) {
        const auto& b = j.at("bspline_surface");
        cfg.bsplineSurface.degreeU       = getOrDefault<int>        (b, "degree_u",       3,        false);
        cfg.bsplineSurface.degreeV       = getOrDefault<int>        (b, "degree_v",       3,        false);
        cfg.bsplineSurface.nCtrlU        = getOrDefault<int>        (b, "n_ctrl_u",       6,        false);
        cfg.bsplineSurface.nCtrlV        = getOrDefault<int>        (b, "n_ctrl_v",       6,        false);
        cfg.bsplineSurface.knotPlacement = getOrDefault<std::string>(b, "knot_placement", "uniform",false);

        for (int deg : {cfg.bsplineSurface.degreeU, cfg.bsplineSurface.degreeV}) {
            if (deg < 1 || deg > 5) {
                throw ConfigException(
                    "ConfigLoader: spatial.bspline_surface.degree must be in [1, 5].");
            }
        }
        if (cfg.bsplineSurface.nCtrlU < cfg.bsplineSurface.degreeU + 1 ||
            cfg.bsplineSurface.nCtrlV < cfg.bsplineSurface.degreeV + 1) {
            throw ConfigException(
                "ConfigLoader: spatial.bspline_surface.n_ctrl must be >= degree + 1.");
        }
        if (cfg.bsplineSurface.knotPlacement != "uniform" &&
            cfg.bsplineSurface.knotPlacement != "chord_length") {
            throw ConfigException(
                "ConfigLoader: spatial.bspline_surface.knot_placement '"
                + cfg.bsplineSurface.knotPlacement
                + "' not recognised. Valid: uniform, chord_length.");
        }
    }

    // ---- input sub-section --------------------------------------------------
    if (j.contains("input")) {
        const auto& inp = j.at("input");
 
        cfg.input.file          = getOrDefault<std::string>(inp, "file",           "",    false);
        cfg.input.commentPrefix = getOrDefault<std::string>(inp, "comment_prefix", "#",   false);
        cfg.input.noDataValue   = getOrDefault<double>     (inp, "no_data_value",  -999.0,false);
        cfg.input.noDataTolerance=getOrDefault<double>     (inp, "no_data_tolerance",0.01,false);
        cfg.input.xColumn       = getOrDefault<int>        (inp, "x_column",       0,     false);
        cfg.input.yColumn       = getOrDefault<int>        (inp, "y_column",       1,     false);
        cfg.input.coordinateUnit= getOrDefault<std::string>(inp, "coordinate_unit","",    false);
 
        // delimiter: stored as single char; JSON gives a string.
        {
            const std::string delimStr =
                getOrDefault<std::string>(inp, "delimiter", " ", false);
            if (delimStr.empty()) {
                cfg.input.delimiter = ' ';
            } else if (delimStr == "\\t" || delimStr == "\t") {
                cfg.input.delimiter = '\t';
            } else {
                cfg.input.delimiter = delimStr[0];
            }
        }
 
        // value_columns: optional array of ints.
        if (inp.contains("value_columns") && inp.at("value_columns").is_array()) {
            cfg.input.valueColumns =
                inp.at("value_columns").get<std::vector<int>>();
        }
 
        // Validate.
        if (cfg.input.file.empty()) {
            throw ConfigException(
                "ConfigLoader: spatial.input.file must not be empty.");
        }
        const std::vector<std::string> validPrefixes = {
            "#", "%", "!", "//", ";", "*"
        };
        bool prefixOk = false;
        for (const auto& p : validPrefixes) {
            if (p == cfg.input.commentPrefix) { prefixOk = true; break; }
        }
        if (!prefixOk) {
            throw ConfigException(
                "ConfigLoader: spatial.input.comment_prefix '"
                + cfg.input.commentPrefix
                + "' not recognised. Valid: #, %, !, //, ;, *");
        }
        if (cfg.input.xColumn < 0) {
            throw ConfigException(
                "ConfigLoader: spatial.input.x_column must be >= 0.");
        }
        if (cfg.input.yColumn < 0) {
            throw ConfigException(
                "ConfigLoader: spatial.input.y_column must be >= 0.");
        }
        if (cfg.input.xColumn == cfg.input.yColumn) {
            throw ConfigException(
                "ConfigLoader: spatial.input.x_column and y_column must differ.");
        }
        if (cfg.input.noDataTolerance < 0.0) {
            throw ConfigException(
                "ConfigLoader: spatial.input.no_data_tolerance must be >= 0.");
        }
    } else {
        return cfg;
    }

    return cfg;
}

// =============================================================================
//  _parseGeodesy implementation -- add to configLoader.cpp
// =============================================================================
 
GeodesyConfig ConfigLoader::_parseGeodesy(const nlohmann::json& j)
{
    GeodesyConfig cfg;
 
    if (j.empty()) return cfg;
 
    cfg.task = j.value("task", "transform");
    if (cfg.task != "transform" && cfg.task != "distance" && cfg.task != "monte_carlo") {
        throw ConfigException(
            "ConfigLoader: geodesy.task '" + cfg.task
            + "' not recognised. Valid: transform, distance, monte_carlo.");
    }
 
    cfg.outputSystem = j.value("output_system", "geod");
    {
        static const std::vector<std::string> validSys{
            "ecef", "geod", "geodetic", "sphere", "enu"};
        if (std::find(validSys.begin(), validSys.end(), cfg.outputSystem) == validSys.end()) {
            throw ConfigException(
                "ConfigLoader: geodesy.output_system '" + cfg.outputSystem + "' not recognised.");
        }
    }
 
    cfg.ellipsoid = j.value("ellipsoid", "WGS84");
    {
        static const std::vector<std::string> validEll{
            "WGS84", "WGS-84", "GRS80", "GRS-80",
            "Bessel", "Krasovsky", "Clarke1866", "Clarke-1866"};
        if (std::find(validEll.begin(), validEll.end(), cfg.ellipsoid) == validEll.end()) {
            throw ConfigException(
                "ConfigLoader: geodesy.ellipsoid '" + cfg.ellipsoid + "' not recognised.");
        }
    }
 
    cfg.refBody = j.value("ref_body", "ellipsoid");
    if (cfg.refBody != "ellipsoid" && cfg.refBody != "sphere") {
        throw ConfigException(
            "ConfigLoader: geodesy.ref_body '" + cfg.refBody
            + "' not recognised. Valid: ellipsoid, sphere.");
    }
 
    cfg.distanceMethod = j.value("distance_method", "vincenty");
    if (cfg.distanceMethod != "vincenty" && cfg.distanceMethod != "haversine") {
        throw ConfigException(
            "ConfigLoader: geodesy.distance_method '" + cfg.distanceMethod
            + "' not recognised. Valid: vincenty, haversine.");
    }
 
    cfg.mcSamples = j.value("mc_samples", 1000);
    if (cfg.mcSamples < 10) {
        throw ConfigException(
            "ConfigLoader: geodesy.mc_samples must be >= 10, got "
            + std::to_string(cfg.mcSamples) + ".");
    }
 
    cfg.mcTolerance = j.value("mc_tolerance", 0.05);
    if (cfg.mcTolerance <= 0.0 || cfg.mcTolerance >= 1.0) {
        throw ConfigException(
            "ConfigLoader: geodesy.mc_tolerance must be in (0, 1).");
    }
 
    cfg.confidenceLevel = j.value("confidence_level", 0.95);
    if (cfg.confidenceLevel <= 0.0 || cfg.confidenceLevel >= 1.0) {
        throw ConfigException(
            "ConfigLoader: geodesy.confidence_level must be in (0, 1).");
    }
 
    // ENU origin
    if (j.contains("enu_origin")) {
        const auto& o = j["enu_origin"];
        cfg.enuOrigin.lat = o.value("lat", 0.0);
        cfg.enuOrigin.lon = o.value("lon", 0.0);
        cfg.enuOrigin.h   = o.value("h",   0.0);
        if (cfg.enuOrigin.lat < -90.0 || cfg.enuOrigin.lat > 90.0) {
            throw ConfigException(
                "ConfigLoader: geodesy.enu_origin.lat must be in [-90, 90].");
        }
        if (cfg.enuOrigin.lon < -180.0 || cfg.enuOrigin.lon > 180.0) {
            throw ConfigException(
                "ConfigLoader: geodesy.enu_origin.lon must be in [-180, 180].");
        }
    }
 
    // Input section
    if (j.contains("input")) {
        const auto& i      = j["input"];
        cfg.input.file     = i.value("file",        "");
        cfg.input.delimiter= i.value("delimiter",   ";");
        cfg.input.coordSystem = i.value("coord_system", "ecef");
        cfg.input.stateSize   = i.value("state_size",   3);
 
        if (cfg.input.file.empty()) {
            throw ConfigException(
                "ConfigLoader: geodesy.input.file must not be empty.");
        }
        if (cfg.input.stateSize != 3 && cfg.input.stateSize != 6) {
            throw ConfigException(
                "ConfigLoader: geodesy.input.state_size must be 3 or 6, got "
                + std::to_string(cfg.input.stateSize) + ".");
        }
        {
            static const std::vector<std::string> validSys{
                "ecef", "geod", "geodetic", "sphere", "enu"};
            if (std::find(validSys.begin(), validSys.end(), cfg.input.coordSystem)
                == validSys.end()) {
                throw ConfigException(
                    "ConfigLoader: geodesy.input.coord_system '"
                    + cfg.input.coordSystem + "' not recognised.");
            }
        }
    } else {
        throw ConfigException(
            "ConfigLoader: geodesy.input section is required for loki_geodesy.");
    }
 
    return cfg;
}

MultivariateConfig ConfigLoader::_parseMultivariate(const nlohmann::json& j,
                                                     const std::filesystem::path& inputDir)
{
    MultivariateConfig cfg;

    // -- input ----------------------------------------------------------------
    if (j.contains("input")) {
        const auto& inp = j["input"];

        cfg.input.syncStrategy         = inp.value("sync_strategy",          "inner");
        cfg.input.syncToleranceSeconds = inp.value("sync_tolerance_seconds",  1.0);

        if (cfg.input.syncStrategy != "inner" && cfg.input.syncStrategy != "outer") {
            throw ConfigException(
                "ConfigLoader: multivariate.input.sync_strategy must be "
                "'inner' or 'outer', got '" + cfg.input.syncStrategy + "'.");
        }
        if (cfg.input.syncToleranceSeconds < 0.0) {
            throw ConfigException(
                "ConfigLoader: multivariate.input.sync_tolerance_seconds must be >= 0.");
        }

        if (inp.contains("files") && inp["files"].is_array()) {
            for (const auto& fj : inp["files"]) {
                MultivariateFileConfig fc;

                if (!fj.contains("path") || fj["path"].get<std::string>().empty()) {
                    throw ConfigException(
                        "ConfigLoader: each entry in multivariate.input.files "
                        "must have a non-empty 'path' field.");
                }
                fc.path = _resolvePath(fj["path"].get<std::string>(), inputDir).string();

                if (fj.contains("columns") && fj["columns"].is_array()) {
                    fc.columns = fj["columns"].get<std::vector<int>>();
                    // Remove non-positive indices (guard against user typos).
                    fc.columns.erase(
                        std::remove_if(fc.columns.begin(), fc.columns.end(),
                                       [](int c){ return c <= 0; }),
                        fc.columns.end());
                }

                fc.timeFormat  = fj.value("time_format",  "mjd");
                fc.delimiter   = fj.value("delimiter",    " ");

                // Convert "\t" string to actual tab character.
                if (fc.delimiter == "\\t") fc.delimiter = "\t";

                const std::string cmtStr = fj.value("comment_char", "%");
                fc.commentChar = cmtStr.empty() ? '%' : cmtStr.front();

                if (fj.contains("time_columns") && fj["time_columns"].is_array()) {
                    fc.timeColumns = fj["time_columns"].get<std::vector<int>>();
                } else {
                    fc.timeColumns = {0};
                }

                cfg.input.files.push_back(std::move(fc));
            }
        }

        if (cfg.input.files.empty()) {
            LOKI_WARNING("ConfigLoader: multivariate.input.files is empty -- "
                         "MultivariateAssembler will have nothing to process.");
        }
    }

    // -- preprocessing --------------------------------------------------------
    if (j.contains("preprocessing")) {
        const auto& pp = j["preprocessing"];
        cfg.preprocessing.standardize     = pp.value("standardize",      true);
        cfg.preprocessing.applyGapFilling = pp.value("apply_gap_filling", true);

        if (pp.contains("gap_filling")) {
            const auto& gf = pp["gap_filling"];
            cfg.preprocessing.gapStrategy   = gf.value("strategy",        "linear");
            cfg.preprocessing.maxFillLength  =
                static_cast<std::size_t>(gf.value("max_fill_length", 0));
        }
    }

    // -- ccf ------------------------------------------------------------------
    if (j.contains("ccf")) {
        const auto& c = j["ccf"];
        cfg.ccf.enabled           = c.value("enabled",            true);
        cfg.ccf.maxLag            = c.value("max_lag",            100);
        cfg.ccf.significanceLevel = c.value("significance_level", 0.05);

        if (cfg.ccf.maxLag < 1) {
            throw ConfigException(
                "ConfigLoader: multivariate.ccf.max_lag must be >= 1.");
        }
    }

    // -- pca ------------------------------------------------------------------
    if (j.contains("pca")) {
        const auto& p = j["pca"];
        cfg.pca.enabled                   = p.value("enabled",                      true);
        cfg.pca.nComponents               = p.value("n_components",                 0);
        cfg.pca.varianceThreshold         = p.value("variance_threshold",           0.95);
        cfg.pca.useRandomizedSvd          = p.value("use_randomized_svd",           false);
        cfg.pca.randomizedSvdOversampling = p.value("randomized_svd_oversampling",  10);

        if (cfg.pca.nComponents < 0) {
            throw ConfigException(
                "ConfigLoader: multivariate.pca.n_components must be >= 0.");
        }
        if (cfg.pca.varianceThreshold <= 0.0 || cfg.pca.varianceThreshold > 1.0) {
            throw ConfigException(
                "ConfigLoader: multivariate.pca.variance_threshold must be in (0, 1].");
        }
    }

    // -- mssa -----------------------------------------------------------------
    if (j.contains("mssa")) {
        const auto& m = j["mssa"];
        cfg.mssa.enabled          = m.value("enabled",            false);
        cfg.mssa.window           = m.value("window",             1461);
        cfg.mssa.nComponents      = m.value("n_components",       6);
        cfg.mssa.useRandomizedSvd = m.value("use_randomized_svd", false);

        if (cfg.mssa.window < 2) {
            throw ConfigException(
                "ConfigLoader: multivariate.mssa.window must be >= 2.");
        }
        if (cfg.mssa.nComponents < 1) {
            throw ConfigException(
                "ConfigLoader: multivariate.mssa.n_components must be >= 1.");
        }
    }

    // -- var ------------------------------------------------------------------
    if (j.contains("var")) {
        const auto& v = j["var"];
        cfg.var_.enabled                  = v.value("enabled",                     true);
        cfg.var_.maxOrder                 = v.value("max_order",                   10);
        cfg.var_.orderCriterion           = v.value("order_criterion",             "aic");
        cfg.var_.granger                  = v.value("granger",                     true);
        cfg.var_.grangerSignificanceLevel = v.value("granger_significance_level",  0.05);

        if (cfg.var_.maxOrder < 1) {
            throw ConfigException(
                "ConfigLoader: multivariate.var.max_order must be >= 1.");
        }
        static const std::vector<std::string> validCrit{"aic", "bic", "hqc"};
        if (std::find(validCrit.begin(), validCrit.end(), cfg.var_.orderCriterion)
                == validCrit.end()) {
            throw ConfigException(
                "ConfigLoader: multivariate.var.order_criterion must be "
                "'aic', 'bic', or 'hqc', got '" + cfg.var_.orderCriterion + "'.");
        }
    }

    // -- factor ---------------------------------------------------------------
    if (j.contains("factor")) {
        const auto& f = j["factor"];
        cfg.factor.enabled   = f.value("enabled",   false);
        cfg.factor.nFactors  = f.value("n_factors",  3);
        cfg.factor.rotation  = f.value("rotation",  "varimax");
        cfg.factor.maxIter   = f.value("max_iter",   1000);
        cfg.factor.tolerance = f.value("tolerance",  1.0e-6);

        if (cfg.factor.nFactors < 1) {
            throw ConfigException(
                "ConfigLoader: multivariate.factor.n_factors must be >= 1.");
        }
        if (cfg.factor.rotation != "varimax" && cfg.factor.rotation != "none") {
            throw ConfigException(
                "ConfigLoader: multivariate.factor.rotation must be "
                "'varimax' or 'none', got '" + cfg.factor.rotation + "'.");
        }
    }

    // -- cca ------------------------------------------------------------------
    if (j.contains("cca")) {
        const auto& c = j["cca"];
        cfg.cca.enabled     = c.value("enabled",      false);
        cfg.cca.nComponents = c.value("n_components", 0);

        if (c.contains("group_x") && c["group_x"].is_array()) {
            cfg.cca.groupX = c["group_x"].get<std::vector<int>>();
        }
        if (c.contains("group_y") && c["group_y"].is_array()) {
            cfg.cca.groupY = c["group_y"].get<std::vector<int>>();
        }
        if (cfg.cca.enabled && (cfg.cca.groupX.empty() || cfg.cca.groupY.empty())) {
            throw ConfigException(
                "ConfigLoader: multivariate.cca requires non-empty "
                "group_x and group_y when enabled.");
        }
        if (cfg.cca.nComponents < 0) {
            throw ConfigException(
                "ConfigLoader: multivariate.cca.n_components must be >= 0.");
        }
    }

    // -- lda ------------------------------------------------------------------
    if (j.contains("lda")) {
        const auto& l = j["lda"];
        cfg.lda.enabled      = l.value("enabled",       false);
        cfg.lda.groupsColumn = l.value("groups_column", "group");
        cfg.lda.useQda       = l.value("use_qda",       false);

        if (cfg.lda.enabled && cfg.lda.groupsColumn.empty()) {
            throw ConfigException(
                "ConfigLoader: multivariate.lda.groups_column must not be empty.");
        }
    }

    // -- mahalanobis ----------------------------------------------------------
    if (j.contains("mahalanobis")) {
        const auto& m = j["mahalanobis"];
        cfg.mahalanobis.enabled           = m.value("enabled",            false);
        cfg.mahalanobis.robust            = m.value("robust",             true);
        cfg.mahalanobis.significanceLevel = m.value("significance_level", 0.05);
        if (cfg.mahalanobis.significanceLevel <= 0.0 ||
            cfg.mahalanobis.significanceLevel >= 1.0) {
            throw ConfigException(
                "ConfigLoader: multivariate.mahalanobis.significance_level "
                "must be in (0, 1).");
        }
    }

    // -- manova ---------------------------------------------------------------
    if (j.contains("manova")) {
        const auto& m = j["manova"];
        cfg.manova.enabled          = m.value("enabled",            false);
        cfg.manova.groupsColumn     = m.value("groups_column",      "group");
        cfg.manova.significanceLevel= m.value("significance_level", 0.05);
        if (cfg.manova.enabled && cfg.manova.groupsColumn.empty()) {
            throw ConfigException(
                "ConfigLoader: multivariate.manova.groups_column must not be empty.");
        }
    }

    return cfg;
}

namespace {

/// Matches a file name against a pattern with * (any text) and ? (one character).
bool matchesWildcard(const std::string& name, const std::string& pattern)
{
    std::size_t n = 0, p = 0;
    std::size_t star = std::string::npos, mark = 0;
    while (n < name.size()) {
        if (p < pattern.size() && pattern[p] == '*') {
            star = p++;
            mark = n;
        } else if (p < pattern.size() && (pattern[p] == '?' || pattern[p] == name[n])) {
            ++p;
            ++n;
        } else if (star != std::string::npos) {
            p = star + 1;
            n = ++mark;
        } else {
            return false;
        }
    }
    while (p < pattern.size() && pattern[p] == '*') ++p;
    return p == pattern.size();
}

/// Expands * and ? in the file name of a path; other paths are returned as is.
std::vector<std::filesystem::path> expandWildcard(const std::filesystem::path& path)
{
    const std::string pattern = path.filename().string();
    if (pattern.find_first_of("*?") == std::string::npos) return {path};
    std::vector<std::filesystem::path> out;
    std::error_code ec;
    for (const auto& e : std::filesystem::directory_iterator(path.parent_path(), ec))
        if (e.is_regular_file() && matchesWildcard(e.path().filename().string(), pattern))
            out.push_back(e.path());
    if (out.empty())
        throw ConfigException("ConfigLoader: gnss.obs_file: no file matches '"
                              + path.string() + "'.");
    std::sort(out.begin(), out.end());
    return out;
}

} // namespace

GnssConfig ConfigLoader::_parseGnss(const nlohmann::json& j,
                                     const std::filesystem::path& workspaceDir)
{
    GnssConfig cfg;
 
    // -- task / mode -----------------------------------------------------------
    cfg.task = j.value("task", "parse");
    const std::vector<std::string> validTasks{
        "parse","spp","ppp","ppp_ar","rtk","kinematic_spp","kinematic_ppp"};
    if (std::find(validTasks.begin(), validTasks.end(), cfg.task) == validTasks.end())
        throw ConfigException(
            "ConfigLoader: gnss.task invalid: '" + cfg.task + "'.");
 
    cfg.mode = j.value("mode", "static");
    if (cfg.mode != "static" && cfg.mode != "kinematic")
        throw ConfigException(
            "ConfigLoader: gnss.mode must be 'static' or 'kinematic'.");
 
    // -- station / date --------------------------------------------------------
    cfg.station = j.value("station", "UNKN");
    if (cfg.station.size() > 9) cfg.station = cfg.station.substr(0, 9);
    cfg.year = j.value("year", 0);
    cfg.doy  = j.value("doy",  0);
 
    // -- crx2rnx ---------------------------------------------------------------
    {
        const std::string raw = j.value("crx2rnx_path", "tools/hatanaka/CRX2RNX");
        cfg.crx2rnxPath = _resolvePath(raw, std::filesystem::current_path()).string();
    }
 
    // -- nav / obs files -------------------------------------------------------
    auto toFwd = [](std::filesystem::path p) {
        std::string s = p.string();
        for (char& c : s) { if (c == '\\') c = '/'; }
        return s;
    };
    if (j.contains("nav_file") && !j["nav_file"].get<std::string>().empty())
        cfg.navFile = toFwd(_resolvePath(j["nav_file"].get<std::string>(), workspaceDir));
    // obs_file: one path, a path with * or ? in the file name, or a list of both.
    if (j.contains("obs_file")) {
        const auto raw = j["obs_file"].is_array()
            ? j["obs_file"].get<std::vector<std::string>>()
            : std::vector<std::string>{j["obs_file"].get<std::string>()};
        for (const auto& r : raw) {
            if (r.empty()) continue;
            for (const auto& p : expandWildcard(_resolvePath(r, workspaceDir)))
                cfg.obsFiles.push_back(toFwd(p));
        }
        if (!cfg.obsFiles.empty()) cfg.obsFile = cfg.obsFiles.front();
    }
 
    // -- constellations / elevation mask ---------------------------------------
    if (j.contains("constellations") && j["constellations"].is_array())
        cfg.constellations = j["constellations"].get<std::vector<std::string>>();
    cfg.elevationMaskDeg = j.value("elevation_mask_deg", 10.0);
    if (cfg.elevationMaskDeg < 0.0 || cfg.elevationMaskDeg > 90.0)
        throw ConfigException("ConfigLoader: gnss.elevation_mask_deg must be in [0,90].");
 
    // -- spp -------------------------------------------------------------------
    if (j.contains("spp")) {
        const auto& s = j["spp"];
        cfg.spp.enabled               = s.value("enabled",                 false);
        cfg.spp.maxIterations         = s.value("max_iterations",          20);
        cfg.spp.convergenceThresholdM = s.value("convergence_threshold_m", 0.01);
        cfg.spp.weighting             = s.value("weighting",               "elevation");
        if (cfg.spp.weighting != "elevation" && cfg.spp.weighting != "uniform")
            throw ConfigException(
                "ConfigLoader: gnss.spp.weighting must be 'elevation' or 'uniform'.");
    }
 
    // -- ppp -------------------------------------------------------------------
     if (j.contains("ppp")) {
        const auto& p = j["ppp"];
        cfg.ppp.enabled               = p.value("enabled",                 false);
        cfg.ppp.ifCombination         = p.value("if_combination",          true);
        cfg.ppp.ambiguityResolution   = p.value("ambiguity_resolution",    false);
        cfg.ppp.maxIterations         = p.value("max_iterations",          20);
        cfg.ppp.convergenceThresholdM = p.value("convergence_threshold_m", 0.001);
 
        auto pppPath = [&](const std::string& key) -> std::string {
            if (!p.contains(key) || p[key].get<std::string>().empty()) return {};
            return _resolvePath(p[key].get<std::string>(), workspaceDir).string();
        };
 
        cfg.ppp.sp3File         = pppPath("sp3_file");
        cfg.ppp.clkFile         = pppPath("clk_file");
        cfg.ppp.antexFile       = pppPath("antex_file");
        cfg.ppp.vmf3File        = pppPath("vmf3_file");
        cfg.ppp.oceanLoadingBlq = pppPath("ocean_loading_blq");
        cfg.ppp.osbFile         = pppPath("osb_file");   // unified -- removed osb_file duplicate
        // Empty sp3_file / clk_file are allowed: loki_gnss looks the products
        // up in gnss.download.data_dir and reports a clear error if absent.
    }

    // -- download --------------------------------------------------------------
    {
        const nlohmann::json d = j.value("download", nlohmann::json::object());
        const std::string dataDir = d.value("data_dir", std::string("INPUT/GNSS/gnss_data"));
        cfg.download.dataDir   = toFwd(_resolvePath(dataDir, workspaceDir));
        cfg.download.stationId = d.value("station_id", std::string{});
        if (!cfg.download.stationId.empty() && cfg.download.stationId.size() != 9)
            throw ConfigException(
                "ConfigLoader: gnss.download.station_id must have 9 characters "
                "(e.g. 'GOPE00CZE'), got '" + cfg.download.stationId + "'.");
        if (d.contains("products") && d["products"].is_array())
            cfg.download.products = d["products"].get<std::vector<std::string>>();
        if (d.contains("orbit_products") && d["orbit_products"].is_array())
            cfg.download.orbitProducts = d["orbit_products"].get<std::vector<std::string>>();
        cfg.download.overwrite     = d.value("overwrite",        false);
        cfg.download.stallTimeoutS = d.value("stall_timeout_s",  60);
        if (cfg.download.stallTimeoutS <= 0)
            throw ConfigException("ConfigLoader: gnss.download.stall_timeout_s must be > 0.");
    }
 
    // -- rtk -------------------------------------------------------------------
    if (j.contains("rtk")) {
        const auto& r = j["rtk"];
        cfg.rtk.enabled               = r.value("enabled",                 false);
        cfg.rtk.maxIterations         = r.value("max_iterations",          20);
        cfg.rtk.convergenceThresholdM = r.value("convergence_threshold_m", 0.001);
        cfg.rtk.baseSource            = r.value("base_source",             "");
        cfg.rtk.baseX                 = r.value("base_x",                  0.0);
        cfg.rtk.baseY                 = r.value("base_y",                  0.0);
        cfg.rtk.baseZ                 = r.value("base_z",                  0.0);
        if (r.contains("base_obs_file") && !r["base_obs_file"].get<std::string>().empty())
            cfg.rtk.baseObsFile = toFwd(_resolvePath(
                r["base_obs_file"].get<std::string>(), workspaceDir));
    }
 
    // -- kinematic -------------------------------------------------------------
    if (j.contains("kinematic")) {
        const auto& k = j["kinematic"];
        cfg.kinematic.processNoisePosM2s = k.value("process_noise_pos_m2s", 0.0);
        cfg.kinematic.processNoiseVelM2s3 = k.value("process_noise_vel_m2s3", 1.0);
        cfg.kinematic.filterDirection    = k.value("filter_direction",      "combined");
        cfg.kinematic.convergedSigmaM    = k.value("converged_sigma_m",     0.10);
        cfg.kinematic.maxGapS            = k.value("max_gap_s",             5.0);
        cfg.kinematic.antennaHeightM     = k.value("antenna_height_m",      0.0);
        cfg.kinematic.processNoiseClkM2s = k.value("process_noise_clk_m2s", 1.0e4);
        cfg.kinematic.outputTrajectory   = k.value("output_trajectory",     true);
        cfg.kinematic.mapVisualization   = k.value("map_visualization",     false);
        if (cfg.kinematic.filterDirection != "combined" && cfg.kinematic.filterDirection != "forward")
            throw ConfigException(
                "ConfigLoader: gnss.kinematic.filter_direction must be 'combined' or 'forward'.");
        if (cfg.kinematic.processNoisePosM2s < 0.0 || cfg.kinematic.processNoiseVelM2s3 <= 0.0
            || cfg.kinematic.processNoiseClkM2s <= 0.0)
            throw ConfigException(
                "ConfigLoader: gnss.kinematic process noise must be positive "
                "(process_noise_pos_m2s may be 0).");
        if (cfg.kinematic.convergedSigmaM <= 0.0 || cfg.kinematic.maxGapS <= 0.0)
            throw ConfigException(
                "ConfigLoader: gnss.kinematic.converged_sigma_m and max_gap_s must be > 0.");
    }
    // task "kinematic_ppp" is a shortcut for mode "kinematic" with PPP enabled.
    if (cfg.task == "kinematic_ppp") {
        cfg.mode        = "kinematic";
        cfg.ppp.enabled = true;
    }
 
    // -- corrections -----------------------------------------------------------
    if (j.contains("corrections")) {
        const auto& c = j["corrections"];
        cfg.corrections.ionosphere   = c.value("ionosphere",    "klobuchar");
        cfg.corrections.troposphere  = c.value("troposphere",   "saastamoinen");
        cfg.corrections.sagnac       = c.value("sagnac",        true);
        cfg.corrections.solidTides   = c.value("solid_tides",   false);
        cfg.corrections.oceanLoading = c.value("ocean_loading", false);
        cfg.corrections.phaseWindup  = c.value("phase_windup",  false);
        cfg.corrections.pcoPcv       = c.value("pco_pcv",       false);
        // Note: "relativistic" key silently ignored if present -- dtr is
        // always active in KeplerOrbit::_keplerPropagate().
 
        const std::vector<std::string> validIono{"klobuchar","ionex","none"};
        if (std::find(validIono.begin(), validIono.end(),
                      cfg.corrections.ionosphere) == validIono.end())
            throw ConfigException(
                "ConfigLoader: gnss.corrections.ionosphere must be "
                "'klobuchar', 'ionex', or 'none'.");
 
        const std::vector<std::string> validTropo{"saastamoinen","vmf3","none"};
        if (std::find(validTropo.begin(), validTropo.end(),
                      cfg.corrections.troposphere) == validTropo.end())
            throw ConfigException(
                "ConfigLoader: gnss.corrections.troposphere must be "
                "'saastamoinen', 'vmf3', or 'none'.");
    }
 
    // -- quality ---------------------------------------------------------------
    if (j.contains("quality")) {
        const auto& q = j["quality"];
        cfg.quality.raim      = q.value("raim",      false);
        cfg.quality.residuals = q.value("residuals", false);
        cfg.quality.dop       = q.value("dop",       false);
    }
 
    // -- figures ---------------------------------------------------------------
    if (j.contains("figures")) {
        const auto& f = j["figures"];
        cfg.figures.satcount              = f.value("satcount",              true);
        cfg.figures.elevation             = f.value("elevation",             true);
        cfg.figures.skyplotConstellation  = f.value("skyplot_constellation", true);
        cfg.figures.skyplotPrn            = f.value("skyplot_prn",           true);
        cfg.figures.dop                   = f.value("dop",                   true);
 
        if (f.contains("spp")) {
            const auto& fs = f["spp"];
            cfg.figures.spp.clockbias       = fs.value("clockbias",        true);
            cfg.figures.spp.residuals       = fs.value("residuals",        true);
            cfg.figures.spp.isb             = fs.value("isb",              true);
            cfg.figures.spp.positionEcef    = fs.value("position_ecef",    false);
            cfg.figures.spp.positionError   = fs.value("position_error",   true);
            cfg.figures.spp.positionScatter = fs.value("position_scatter", true);
        }
        if (f.contains("ppp")) {
            const auto& fp = f["ppp"];
            cfg.figures.ppp.positionError = fp.value("position_error", true);
            cfg.figures.ppp.troposphere   = fp.value("troposphere",    true);
            cfg.figures.ppp.ambiguity     = fp.value("ambiguity",      true);
            cfg.figures.ppp.clockBias     = fp.value("clock_bias",     true);
        }
        if (f.contains("rtk")) {
            const auto& fr = f["rtk"];
            cfg.figures.rtk.positionError  = fr.value("position_error",  true);
            cfg.figures.rtk.baselineLength = fr.value("baseline_length", true);
        }
    }
 
    // -- reference_position ----------------------------------------------------
    if (j.contains("reference_position")) {
        const auto& r = j["reference_position"];
        cfg.referencePosition.enabled = r.value("enabled", false);
        cfg.referencePosition.x       = r.value("x",       0.0);
        cfg.referencePosition.y       = r.value("y",       0.0);
        cfg.referencePosition.z       = r.value("z",       0.0);
        cfg.referencePosition.source  = r.value("source",  "");
    }
 
    return cfg;
}

} // namespace loki