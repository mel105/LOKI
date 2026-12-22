#pragma once

#include <filesystem>
#include <string>
#include <vector>
#include <map>

#include "loki/core/logger.hpp"
#include "loki/core/nanPolicy.hpp"

namespace loki {

// -----------------------------------------------------------------------------
//  TimeFormat
// -----------------------------------------------------------------------------

enum class TimeFormat {
    INDEX,
    GPS_TOTAL_SECONDS,
    GPS_WEEK_SOW,
    UTC,
    MJD,
    UNIX
};

// -----------------------------------------------------------------------------
//  InputMode
// -----------------------------------------------------------------------------

enum class InputMode {
    SINGLE_FILE,
    FILE_LIST,
    SCAN_DIRECTORY
};

// -----------------------------------------------------------------------------
//  MergeStrategy
// -----------------------------------------------------------------------------

enum class MergeStrategy {
    SEPARATE,
    MERGE
};

// -----------------------------------------------------------------------------
//  InputConfig
// -----------------------------------------------------------------------------

struct InputConfig {
    InputMode   mode{InputMode::SINGLE_FILE};

    std::filesystem::path file;
    std::vector<std::filesystem::path> files;
    std::filesystem::path scanDir;

    TimeFormat    timeFormat{TimeFormat::GPS_TOTAL_SECONDS};
    char          delimiter{';'};
    char          commentChar{'%'};

    std::vector<int> columns;
    std::vector<int> timeColumns;

    MergeStrategy mergeStrategy{MergeStrategy::SEPARATE};
};

// -----------------------------------------------------------------------------
//  OutputConfig
// -----------------------------------------------------------------------------

struct OutputConfig {
    LogLevel logLevel{LogLevel::INFO};
};

// -----------------------------------------------------------------------------
//  GapFillingConfig
// -----------------------------------------------------------------------------

struct GapFillingConfig {
    std::string strategy{"linear"};
    int         maxFillLength{0};
    double      gapThresholdFactor{1.5};
    int         minSeriesYears{10};
};

// -----------------------------------------------------------------------------
//  OutlierFilterConfig
// -----------------------------------------------------------------------------

struct OutlierFilterConfig {
    bool        enabled{false};
    std::string method{"mad_bounds"};
    double      madMultiplier{5.0};
    double      iqrMultiplier{1.5};
    double      zscoreThreshold{3.0};
    std::string replacementStrategy{"linear"};
    int         maxFillLength{0};
};

// -----------------------------------------------------------------------------
//  DeseasonalizationConfig
// -----------------------------------------------------------------------------

struct DeseasonalizationConfig {
    std::string strategy{"median_year"};
    int         maWindowSize{365};
    int         medianYearMinYears{5};
};

// -----------------------------------------------------------------------------
//  DetectionConfig
// -----------------------------------------------------------------------------

struct SnhtSection {
    int      nPermutations{999};
    uint64_t seed{0};
};

struct PeltSection {
    std::string penaltyType{"bic"};   ///< "bic" | "aic" | "mbic" | "fixed"
    double      fixedPenalty{0.0};
    int         minSegmentLength{2};
};

struct BocpdSection {
    double hazardLambda{250.0};
    double priorMean{0.0};
    double priorVar{1.0};
    double priorAlpha{1.0};
    double priorBeta{1.0};
    double threshold{0.5};
    int    minSegmentLength{30};
};

struct DetectionConfig {
    std::string  method{"yao_davis"};  ///< "yao_davis" | "snht" | "pelt" | "bocpd"
    int          minSegmentPoints{60};
    double       minSegmentSeconds{0.0};
    std::string  minSegmentDuration{""};
    double       significanceLevel{0.05};
    double       acfDependenceLimit{0.2};
    bool         correctForDependence{true};
    SnhtSection  snht{};
    PeltSection  pelt{};
    BocpdSection bocpd{};
};

// -----------------------------------------------------------------------------
//  HomogeneityConfig
// -----------------------------------------------------------------------------

struct HomogeneityConfig {
    bool                    applyGapFilling{true};
    GapFillingConfig        gapFilling{};
    OutlierFilterConfig     preOutlier{};
    DeseasonalizationConfig deseasonalization{};
    OutlierFilterConfig     postOutlier{};
    DetectionConfig         detection{};
    bool                    applyAdjustment{true};
    std::string             adjustmentReference{"last"};  ///< "first" | "last"
};

// -----------------------------------------------------------------------------
//  OutlierConfig
// -----------------------------------------------------------------------------

struct OutlierConfig {

    struct DeseasonalizationSection {
        std::string strategy{"none"};
        int         maWindowSize{365};
        int         medianYearMinYears{5};
    };

    struct DetectionSection {
        std::string method{"mad"};
        double      iqrMultiplier{1.5};
        double      madMultiplier{3.0};
        double      zscoreThreshold{3.0};
    };

    struct ReplacementSection {
        std::string strategy{"linear"};
        int         maxFillLength{0};
    };

    struct HatMatrixSection {
        int    arOrder           {5};
        double significanceLevel {0.05};
        bool   enabled           {true};
    };

    DeseasonalizationSection deseasonalization{};
    DetectionSection         detection{};
    ReplacementSection       replacement{};
    HatMatrixSection         hatMatrix{};
};

// -----------------------------------------------------------------------------
//  FilterMethod
// -----------------------------------------------------------------------------

enum class FilterMethodEnum {
    MOVING_AVERAGE,
    EMA,
    WEIGHTED_MA,
    KERNEL,
    LOESS,
    SAVITZKY_GOLAY, 
    SPLINE
};

// -----------------------------------------------------------------------------
//  FilterConfig  (sub-configs defined outside to avoid GCC 13 aggregate init bug)
// -----------------------------------------------------------------------------

struct FilterGapFillingConfig {
    std::string strategy{"linear"};
    int         maxFillLength{0};
};

struct MovingAverageFilterConfig {
    int window{365};
};

struct EmaFilterConfig {
    double alpha{0.1};
};

struct WeightedMaFilterConfig {
    std::vector<double> weights{1.0, 2.0, 3.0, 2.0, 1.0};
};

struct KernelFilterConfig {
    double      bandwidth{0.1};
    std::string kernelType{"epanechnikov"};
    double      gaussianCutoff{3.0};
};

struct LoessFilterConfig {
    double      bandwidth{0.25};
    int         degree{1};
    std::string kernelType{"tricube"};
    bool        robust{false};
    int         robustIterations{3};
};

struct SavitzkyGolayFilterConfig {
    int window{11};
    int degree{2};
};

struct SplineFilterConfig {
    int         subsampleStep{0};
    std::string bc{"not_a_knot"};
};

/**
 * @brief Top-level configuration for the loki_filter pipeline.
 */
struct FilterConfig {
    FilterGapFillingConfig    gapFilling{};
    FilterMethodEnum          method{FilterMethodEnum::KERNEL};
    std::string               autoWindowMethod{"silverman_mad"};
    MovingAverageFilterConfig movingAverage{};
    EmaFilterConfig           ema{};
    WeightedMaFilterConfig    weightedMa{};
    KernelFilterConfig        kernel{};
    LoessFilterConfig         loess{};
    SavitzkyGolayFilterConfig savitzkyGolay{};
    SplineFilterConfig        spline{};
};

// -----------------------------------------------------------------------------
//  RegressionMethod
// -----------------------------------------------------------------------------

enum class RegressionMethodEnum {
    LINEAR,
    POLYNOMIAL,
    HARMONIC,
    TREND,
    ROBUST,
    CALIBRATION,
    NONLINEAR
};

// -----------------------------------------------------------------------------
//  NonlinearModel
// -----------------------------------------------------------------------------

enum class NonlinearModelEnum {
    EXPONENTIAL,  ///< a * exp(b * x)
    LOGISTIC,     ///< L / (1 + exp(-k * (x - x0)))
    GAUSSIAN      ///< A * exp(-((x - mu)^2) / (2 * sigma^2))
};

// -----------------------------------------------------------------------------
//  NonlinearConfig  (defined outside RegressionConfig to avoid GCC 13 bug)
// -----------------------------------------------------------------------------

/**
 * @brief Configuration for NonlinearRegressor (Levenberg-Marquardt).
 */
struct NonlinearConfig {
    NonlinearModelEnum  model          {NonlinearModelEnum::EXPONENTIAL};
    std::vector<double> initialParams  {};
    int                 maxIterations  {100};
    double              gradTol        {1.0e-8};
    double              stepTol        {1.0e-8};
    double              lambdaInit     {1.0e-3};
    double              lambdaFactor   {10.0};
    double              confidenceLevel{0.95};
};

// -----------------------------------------------------------------------------
//  RegressionConfig  (sub-configs defined outside to avoid GCC 13 aggregate init bug)
// -----------------------------------------------------------------------------

struct RegressionGapFillingConfig {
    std::string strategy{"linear"};
    int         maxFillLength{0};
};

/**
 * @brief Top-level configuration for the loki_regression pipeline.
 */
struct RegressionConfig {
    RegressionGapFillingConfig gapFilling{};
    RegressionMethodEnum       method{RegressionMethodEnum::LINEAR};
    int                        polynomialDegree{1};
    int                        harmonicTerms{2};
    double                     period{365.25};
    bool                       robust{false};
    int                        robustIterations{10};
    std::string                robustWeightFn{"bisquare"};
    bool                       computePrediction{false};
    double                     predictionHorizon{0.0};
    double                     confidenceLevel{0.95};
    double                     significanceLevel{0.05};
    int                        cvFolds{10};
    NonlinearConfig            nonlinear{};
};

// -----------------------------------------------------------------------------
//  PlotOptionsConfig
// -----------------------------------------------------------------------------

/**
 * @brief Fine-grained options for individual plot types.
 */
struct PlotOptionsConfig {
    int acfMaxLag{0};
    int histogramBins{0};
};

// -----------------------------------------------------------------------------
//  PlotConfig
// -----------------------------------------------------------------------------

/**
 * @brief Configuration for plot output.
 */
struct PlotConfig {
    std::string outputFormat{"png"};
    std::string timeFormat{""};

    PlotOptionsConfig options{};

    // -- Generic plots --------------------------------------------------------
    bool timeSeries {true};
    bool comparison {false};
    bool histogram  {true};
    bool acf        {false};
    bool qqPlot     {false};
    bool boxplot    {false};

    // -- Outlier pipeline plots -----------------------------------------------
    bool originalSeries      {true};
    bool adjustedSeries      {true};
    bool homogComparison     {true};
    bool deseasonalized      {true};
    bool seasonalOverlay     {true};
    bool residualsWithBounds {true};
    bool outlierOverlay      {false};
    bool leveragePlot        {true};   ///< DEH leverage vs time (HatMatrixDetector).

    // -- Homogeneity pipeline plots -------------------------------------------
    bool changePoints     {true};
    bool shiftMagnitudes  {true};
    bool correctionCurve  {true};

    // -- Filter pipeline plots ------------------------------------------------
    bool filterOverlay           {true};
    bool filterOverlayResiduals  {true};
    bool filterResiduals         {false};
    bool filterResidualsAcf      {false};
    bool residualsHistogram      {false};
    bool residualsQq             {false};

    // -- Regression pipeline plots --------------------------------------------
    bool regressionOverlay       {true};
    bool regressionResiduals     {true};
    bool regressionCdfPlot       {false};
    bool regressionQqBands       {true};
    bool regressionResidualAcf   {false};
    bool regressionResidualHist  {false};
    bool regressionInfluence     {false};
    bool regressionLeverage      {false};

    // -- Stationarity pipeline plots ------------------------------------------
    bool pacfPlot                {true};   ///< PACF of residuals with confidence band.
    bool arimaOverlay            {true};   ///< Deseasonalized residuals + ARIMA fitted overlay.
    bool arimaForecast          {false};   ///< Forecast plot with 95% prediction interval.
    bool arimaDiagnostics        {true};   ///< Four-panel residual diagnostics (via loki::Plot).

    // -- SSA pipeline plots ---------------------------------------------------
    bool ssaScree         {true};   ///< Eigenvalue scree plot with cumulative variance.
    bool ssaWCorr         {true};   ///< W-correlation matrix heatmap.
    bool ssaComponents    {true};   ///< First N elementary components vs time.
    bool ssaReconstruction{true};   ///< Original + group reconstructions overlay.

    // -- Decomposition pipeline plots -----------------------------------------
    bool decompOverlay     {true};   ///< Original series with trend overlaid.
    bool decompPanels      {true};   ///< 3-panel stacked: trend / seasonal / residual.
    bool decompDiagnostics {false};  ///< Residual diagnostics (ACF, histogram, QQ).

    // -- Spectral pipeline plots ----------------------------------------------
    bool spectralPsd         {true};   ///< PSD / periodogram plot (log-log or log-linear).
    bool spectralPeaks       {true};   ///< Annotated dominant peaks on PSD plot.
    bool spectralAmplitude   {false};  ///< Amplitude spectrum |X[k]| (linear scale).
    bool spectralPhase       {false};  ///< Phase spectrum atan2(Im,Re) in radians (FFT only).
    bool spectralSpectrogram {false};  ///< 2-D time-frequency heatmap (STFT).

    // -- Kalman pipeline plots ------------------------------------------------
    bool kalmanOverlay     {true};   ///< Original + filtered + (smoothed) + confidence band.
    bool kalmanInnovations {true};   ///< Innovations vs time with +/-2sigma envelope.
    bool kalmanGain        {false};  ///< Kalman gain K[t][0] vs time.
    bool kalmanUncertainty {false};  ///< Filter/smoother std dev sqrt(P[t]) vs time.
    bool kalmanForecast    {true};   ///< Forecast with prediction interval (if steps > 0).
    bool kalmanDiagnostics {false};  ///< 4-panel residual diagnostics (ACF, QQ, histogram).

    // -- QC pipeline plots ----------------------------------------------------
    bool qcCoverage  {true};   ///< Time-axis coverage plot (valid/gap/outlier colour bands).
    bool qcHistogram {true};   ///< Value histogram with normal fit overlay.
    bool qcAcf       {false};  ///< ACF of valid observations.

    // -- Clustering pipeline plots --------------------------------------------
    bool clusteringLabels     {true};  ///< Time axis coloured by cluster label.
    bool clusteringScatter    {true};  ///< 2-D feature scatter coloured by label (>= 2 features).
    bool clusteringSilhouette {true};  ///< Silhouette plot (k-means only).

    // -- Geodesy pipeline plots ------------------------------------------------
    bool geodCovariancePanel {true};  ///< Monte Carlo covariance panel per point.
    bool geodDistanceBar     {true};  ///< Bar chart of geodesic distances.

    // -- Simulate pipeline plots ------------------------------------------------
    bool simulateOverlay       {true};
    bool simulateEnvelope      {true};
    bool simulateBootstrapDist {true};
    bool simulateAcfComparison {true};

    // -- EVT pipeline plots ---------------------------------------------------
    bool evtMeanExcess   {true};   ///< Mean excess plot with selected threshold.
    bool evtStability    {true};   ///< xi and sigma stability vs threshold.
    bool evtReturnLevels {true};   ///< Return level plot with CI band.
    bool evtExceedances  {true};   ///< Empirical CDF of exceedances vs GPD fit.
    bool evtGpdFit       {true};   ///< GPD Q-Q plot.

    // -- Kriging pipeline plots ---------------------------------------------------
    bool krigingVariogram   {true};   ///< Empirical variogram bins + fitted model curve.
    bool krigingPredictions {true};   ///< Original series + Kriging estimates + CI band.
    bool krigingCrossval    {true};   ///< LOO cross-validation errors + std error histogram.

    // -- Spatial analysis (kriging) pipeline plots ---------------------------------
    bool spatialHeatmap   {true};
    bool spatialScatter   {true};
    bool spatialVariogram {true};
    bool spatialCrossval  {true};
    bool spatialVariance  {true};

    // -- Spline pipeline plots ------------------------------------------------
    bool splineOverlay     {true};   ///< Original series + B-spline fit + CI band.
    bool splineResiduals   {true};   ///< Residuals vs sample index + RMSE lines.
    bool splineBasis       {false};  ///< B-spline basis functions N_{i,p}(t). Cluttered for large n.
    bool splineKnots       {true};   ///< Knot positions overlaid on original series.
    bool splineCv          {true};   ///< CV curve: RMSE vs nCtrl with optimum marked.
    bool splineDiagnostics {false};  ///< 4-panel residual diagnostics via Plot::residualDiagnostics().

    // -- Multivariate pipeline plots ------------------------------------------
    bool mvCorrelationMatrix {true};   ///< Pearson correlation matrix heatmap.
    bool mvCcfHeatmap        {true};   ///< Pairwise CCF peak heatmap (max abs corr per pair).
    bool mvPcaScree          {true};   ///< PCA scree plot: eigenvalues + cumulative variance.
    bool mvPcaBiplot         {true};   ///< PCA biplot: scores + loadings in PC1/PC2 space.
    bool mvPcaScores         {true};   ///< PCA scores vs time for retained components.
    bool mvMssaEigenvalues   {true};   ///< MSSA eigenvalue spectrum.
    bool mvMssaComponents    {true};   ///< MSSA reconstructed components vs time.
    bool mvVarCoefficients   {true};   ///< VAR coefficient matrix heatmap per lag.
    bool mvVarResiduals      {true};   ///< VAR residuals vs time (one panel per channel).
    bool mvGrangerHeatmap    {true};   ///< Granger causality F-stat heatmap (channel x channel).
    bool mvFactorLoadings    {false};  ///< Factor loadings heatmap after rotation.
    bool mvCcaScores         {false};  ///< CCA canonical scores scatter (first pair).
    bool mvLdaBoundaries     {false};  ///< LDA/QDA decision boundaries (2-D projection).
    bool mvFactorHeatmap     {true};   ///< Factor loading heatmap (p x k).
    bool mvFactorScores      {false};  ///< Factor scores vs time.
    bool mvCcaCorrelations   {true};   ///< Canonical correlations bar chart.
    bool mvCcaScatterPairs   {false};  ///< Canonical variate scatter per pair.
    bool mvLdaProjection     {true};   ///< LDA 2-D projection scatter.
    bool mvLdaConfusion      {true};   ///< Confusion matrix heatmap.
    bool mvMahalanobisDist   {true};   ///< D^2 vs index with chi^2 threshold.
    bool mvMahalanobisQq     {false};  ///< Chi^2 QQ plot of D^2 values.
    bool mvManovaEigenvalues {true};   ///< Eigenvalues of E^{-1}H.
    bool mvManovaSummary     {true};   ///< Summary table of all four statistics.
};

// -----------------------------------------------------------------------------
//  StatsConfig
// -----------------------------------------------------------------------------

struct StatsConfig {
    bool      enabled   {true};
    NanPolicy nanPolicy {NanPolicy::SKIP};
    bool      hurst     {true};
};

// -----------------------------------------------------------------------------
//  StationarityConfig  (sub-configs defined outside to avoid GCC 13 aggregate init bug)
// -----------------------------------------------------------------------------

struct AdfConfig {
    std::string trendType         {"constant"};  // "none" | "constant" | "trend"
    int         maxLags           {-1};          // -1 = auto via AIC/BIC
    std::string lagSelection      {"aic"};       // "aic" | "bic" | "fixed"
    double      significanceLevel {0.05};
};

struct KpssConfig {
    std::string trendType         {"level"};     // "level" | "trend"
    int         lags              {-1};          // -1 = auto (Newey-West bandwidth)
    double      significanceLevel {0.05};
};

struct PpConfig {
    std::string trendType         {"constant"};  // "none" | "constant" | "trend"
    int         lags              {-1};          // -1 = auto (Newey-West bandwidth)
    double      significanceLevel {0.05};
};

struct StationarityDifferencingConfig {
    bool apply {false};
    int  order {1};
};

struct StationarityTestsConfig {
    bool       adfEnabled      {true};
    bool       kpssEnabled     {true};
    bool       ppEnabled       {true};
    bool       runsTestEnabled {true};
    AdfConfig  adf             {};
    KpssConfig kpss            {};
    PpConfig   pp              {};
};

/**
 * @brief Top-level configuration for the loki_stationarity pipeline.
 */
struct StationarityConfig {
    std::string                    gapFillStrategy   {"linear"};
    int                            gapFillMaxLength  {0};
    DeseasonalizationConfig        deseasonalization {};
    StationarityDifferencingConfig differencing      {};
    StationarityTestsConfig        tests             {};
    double                         significanceLevel {0.05};
};

// -----------------------------------------------------------------------------
//  ArimaConfig  (sub-configs defined outside to avoid GCC 13 aggregate-init bug)
// -----------------------------------------------------------------------------

struct ArimaFitterConfig {
    std::string method        {"css"};   ///< Fitting method: "css" (MLE reserved for future).
    int         maxIterations {200};     ///< Reserved for future MLE use.
    double      tol           {1.0e-8}; ///< Reserved for future MLE use.
};

struct ArimaSarimaConfig {
    int P{0};  ///< Seasonal AR order.
    int D{0};  ///< Seasonal differencing order.
    int Q{0};  ///< Seasonal MA order.
    int s{0};  ///< Seasonal period in samples (0 = no seasonal component).
};

/**
 * @brief Top-level configuration for the loki_arima pipeline.
 */
struct ArimaConfig {
    // Gap filling
    std::string  gapFillStrategy  {"linear"};
    int          gapFillMaxLength {0};

    // Deseasonalization (same options as stationarity)
    DeseasonalizationConfig deseasonalization {};

    // Order
    bool         autoOrder {true};   ///< Auto-select (p,q) via AIC/BIC grid search.
    int          p         {1};      ///< AR order (used if autoOrder=false).
    int          d         {-1};     ///< Differencing order (-1 = auto from StationarityAnalyzer).
    int          q         {0};      ///< MA order (used if autoOrder=false).
    int          maxP      {5};      ///< Grid search upper bound for p.
    int          maxQ      {5};      ///< Grid search upper bound for q.
    std::string  criterion {"aic"};  ///< Order selection criterion: "aic" or "bic".

    // Seasonal (SARIMA -- s=0 disables)
    ArimaSarimaConfig seasonal {};

    // Fitting
    ArimaFitterConfig fitter {};

    // Forecast
    bool         computeForecast   {false};
    double       forecastHorizon   {0.0};    ///< Forecast horizon in days.
    int          forecastTail      {1461};
    double       confidenceLevel   {0.95};
    double       significanceLevel {0.05};
};

// -----------------------------------------------------------------------------
//  SsaConfig  (sub-configs defined outside to avoid GCC 13 aggregate-init bug)
// -----------------------------------------------------------------------------

struct SsaWindowConfig {
    int windowLength    {0};      ///< Explicit window length in samples. 0 = auto.
    int period          {0};      ///< Dominant period in samples (0 = unknown).
    int periodMultiplier{2};      ///< L = period * multiplier when auto and period > 0.
    int maxWindowLength {20000};  ///< Safety cap on auto-selected L (critical for high-rate data).
};

struct SsaGroupingConfig {
    std::string method            {"wcorr"}; ///< "manual" | "wcorr" | "kmeans" | "variance"
    double      wcorrThreshold    {0.8};     ///< W-corr threshold for hierarchical cut (wcorr method).
    int         kmeansK           {0};       ///< Number of clusters (0 = auto via silhouette).
    double      varianceThreshold {0.95};    ///< Cumulative variance kept (variance method).
    std::map<std::string, std::vector<int>> manualGroups; ///< Name -> eigentriple indices (manual method).
};

struct SsaReconstructionConfig {
    std::string method {"diagonal_averaging"}; ///< "diagonal_averaging" | "simple"
};

/**
 * @brief Top-level configuration for the loki_ssa pipeline.
 */
struct SsaConfig {
    std::string             gapFillStrategy    {"linear"};
    int                     gapFillMaxLength   {0};
    DeseasonalizationConfig deseasonalization  {};      ///< Usually "none" -- SSA handles seasonality.
    SsaWindowConfig         window             {};
    SsaGroupingConfig       grouping           {};
    SsaReconstructionConfig reconstruction     {};
    bool                    computeWCorr       {true};
    int                     svdRank            {40};   ///< Randomized SVD rank. 0 = full eigendecomposition.
    int                     svdOversampling    {10};   ///< Extra columns for randomized SVD accuracy.
    int                     svdPowerIter       {2};    ///< Subspace power iterations for randomized SVD.
    int                     wcorrMaxComponents {30};   ///< Max components used in w-corr matrix. 0 = all.
    double                  significanceLevel  {0.05};
    int                     forecastTail       {1461}; ///< Samples shown before forecast in plot.
};

// -----------------------------------------------------------------------------
//  DecompositionConfig  (sub-configs defined outside to avoid GCC 13 aggregate-init bug)
// -----------------------------------------------------------------------------

/// Decomposition method selection.
enum class DecompositionMethodEnum {
    CLASSICAL, ///< Moving-average trend + per-slot seasonal median/mean.
    STL        ///< Cleveland et al. (1990): iterative LOESS trend + seasonal.
};

/**
 * @brief Configuration for the classical decomposition path.
 */
struct ClassicalDecompositionConfig {
    std::string trendFilter  {"moving_average"}; ///< Trend estimator. "moving_average" only for now.
    std::string seasonalType {"median"};          ///< Slot aggregation: "median" | "mean".
};

/**
 * @brief Configuration for the STL decomposition path.
 */
struct StlDecompositionConfig {
    int    nInner     {2};    ///< Inner loop iterations (trend + seasonal passes per outer step).
    int    nOuter     {1};    ///< Outer (robustness) iterations. 0 = no robustness weighting.
    int    sDegree    {1};    ///< Local polynomial degree for seasonal LOESS smoother.
    int    tDegree    {1};    ///< Local polynomial degree for trend LOESS smoother.
    double sBandwidth {0.0};  ///< Seasonal LOESS bandwidth fraction. 0 = auto (1.5 / period).
    double tBandwidth {0.0};  ///< Trend LOESS bandwidth fraction. 0 = auto (1.5 * period / n).
};

/**
 * @brief Top-level configuration for the loki_decomposition pipeline.
 */
struct DecompositionConfig {
    std::string                  gapFillStrategy   {"linear"};
    int                          gapFillMaxLength  {0};
    DecompositionMethodEnum      method            {DecompositionMethodEnum::CLASSICAL};
    int                          period            {1461};  ///< Period in samples.
    ClassicalDecompositionConfig classical         {};
    StlDecompositionConfig       stl               {};
    double                       significanceLevel {0.05};
};

// -----------------------------------------------------------------------------
//  SpectralConfig  (sub-configs defined outside to avoid GCC 13 aggregate-init bug)
// -----------------------------------------------------------------------------

/**
 * @brief Configuration for the FFT / Welch PSD path.
 */
struct SpectralFftConfig {
    std::string windowFunction {"hann"};  ///< "hann" | "hamming" | "blackman" | "flattop" | "rectangular"
    bool        welch          {false};   ///< Enable Welch averaged PSD.
    int         welchSegments  {8};       ///< Number of overlapping segments for Welch method.
    double      welchOverlap   {0.5};     ///< Segment overlap fraction [0, 1).
};

/**
 * @brief Configuration for the Lomb-Scargle periodogram path.
 */
struct SpectralLombScargleConfig {
    double oversampling {4.0};    ///< Frequency grid oversampling factor.
    bool   fastNfft     {false};  ///< Use NFFT approximation for n >= 100k (Press & Rybicki 1989).
    double fapThreshold {0.01};   ///< FAP significance threshold for peak reporting.
};

/**
 * @brief Configuration for the STFT spectrogram.
 */
struct SpectralSpectrogramConfig {
    bool   enabled        {false};
    int    windowLength   {1461};  ///< STFT window in samples.
    double overlap        {0.5};   ///< Window overlap fraction [0, 1).
    double focusPeriodMin {0.0};   ///< Zoom lower bound in days (0 = no zoom).
    double focusPeriodMax {0.0};   ///< Zoom upper bound in days (0 = no zoom).
};

/**
 * @brief Configuration for peak detection and reporting.
 */
struct SpectralPeakConfig {
    int    topN          {10};   ///< Number of top peaks to report.
    double minPeriodDays {0.0};  ///< Ignore peaks below this period in days (0 = no limit).
    double maxPeriodDays {0.0};  ///< Ignore peaks above this period in days (0 = no limit).
};

/**
 * @brief Top-level configuration for the loki_spectral pipeline.
 */
struct SpectralConfig {
    std::string                gapFillStrategy  {"linear"};
    int                        gapFillMaxLength {0};
    std::string                method           {"auto"};  ///< "auto" | "fft" | "lomb_scargle"
    SpectralFftConfig          fft              {};
    SpectralLombScargleConfig  lombScargle      {};
    SpectralSpectrogramConfig  spectrogram      {};
    SpectralPeakConfig         peaks            {};
    double                     significanceLevel{0.05};
};

// -----------------------------------------------------------------------------
//  KalmanConfig  (sub-configs defined outside to avoid GCC 13 aggregate-init bug)
// -----------------------------------------------------------------------------

/**
 * @brief Noise covariance estimation settings for the Kalman filter.
 */
struct KalmanNoiseConfig {
    std::string estimation    {"manual"}; ///< "manual" | "heuristic" | "em"
    double      Q             {1.0};      ///< Process noise variance (manual mode).
    double      R             {1.0};      ///< Measurement noise variance (manual mode).
    double      smoothingFactor{10.0};   ///< Q = R / smoothingFactor (heuristic mode).
    double      QInit         {1.0};      ///< Initial Q for EM.
    double      RInit         {1.0};      ///< Initial R for EM.
    int         emMaxIter     {100};      ///< Maximum EM iterations.
    double      emTol         {1.0e-6};   ///< EM convergence tolerance (relative log-likelihood).
};

/**
 * @brief Forecast settings for the Kalman pipeline.
 */
struct KalmanForecastConfig {
    int    steps          {0};    ///< Prediction steps beyond last observation (0 = no forecast).
    double confidenceLevel{0.95}; ///< Confidence level for prediction interval.
};

// KalmanNoiseConfig and KalmanForecastConfig defined above (GCC 13 pattern).

/**
 * @brief Top-level configuration for the loki_kalman pipeline.
 */
struct KalmanConfig {
    std::string          gapFillStrategy  {"auto"};  ///< "auto"|"linear"|"median_year"|"none"
    int                  gapFillMaxLength {0};        ///< Max gap length to fill (0 = unlimited).
    std::string          model            {"local_level"}; ///< "local_level"|"local_trend"|"constant_velocity"
    KalmanNoiseConfig    noise            {};
    std::string          smoother         {"rts"};    ///< "none" | "rts"
    KalmanForecastConfig forecast         {};
    double               significanceLevel{0.05};
};

// -----------------------------------------------------------------------------
//  QcConfig  (sub-configs defined outside to avoid GCC 13 aggregate-init bug)
// -----------------------------------------------------------------------------

/**
 * @brief Per-method outlier detection settings for the QC pipeline.
 */
struct QcOutlierConfig {
    bool   iqrEnabled      {true};
    double iqrMultiplier   {1.5};
    bool   madEnabled      {true};
    double madMultiplier   {3.0};
    bool   zscoreEnabled   {true};
    double zscoreThreshold {3.0};
};

/**
 * @brief Seasonal feasibility settings for the QC pipeline.
 *
 * Controls whether MEDIAN_YEAR gap filling is recommended and whether
 * the seasonal consistency section runs. Auto-disabled for sub-hourly data.
 */
struct QcSeasonalConfig {
    bool   enabled           {true};  ///< Auto-disabled when median step > 3600 s.
    int    minYearsPerSlot   {5};     ///< Min valid years per MedianYearSeries slot.
    double minMonthCoverage  {0.5};   ///< Min fraction of months with data per year.
};

// QcOutlierConfig and QcSeasonalConfig defined above (GCC 13 pattern).

/**
 * @brief Top-level configuration for the loki_qc pipeline.
 */
struct QcConfig {
    bool             temporalEnabled     {true};   ///< Section 1: coverage analysis.
    bool             statsEnabled        {true};   ///< Section 2: descriptive statistics.
    bool             outlierEnabled      {true};   ///< Section 3: outlier detection.
    bool             samplingEnabled     {true};   ///< Section 4: sampling rate analysis.
    bool             seasonalEnabled     {true};   ///< Section 5: seasonal consistency (auto-disabled).
    bool             hurstEnabled        {true};   ///< Include Hurst exponent (slow for large n).
    int              maWindowSize        {365};    ///< MA window for deseasonalization before outlier detection.
    QcOutlierConfig  outlier             {};
    QcSeasonalConfig seasonal            {};
    double           significanceLevel   {0.05};
    double           uniformityThreshold {0.05};  ///< Fraction of non-uniform steps -> Lomb-Scargle recommended.
    double           minSpanYears        {10.0};  ///< Min span for MEDIAN_YEAR gap fill recommendation.
};


// -----------------------------------------------------------------------------
//  ClusteringConfig  (sub-configs defined outside to avoid GCC 13 aggregate-init bug)
// -----------------------------------------------------------------------------

/**
 * @brief Feature vector selection for clustering.
 */
struct ClusteringFeatureConfig {
    bool value           {true};   ///< Use the series value as a feature.
    bool derivative      {false};  ///< Use signed first difference v[t] - v[t-1].
    bool absDerivative   {false};  ///< Use |v[t] - v[t-1]|.
    bool secondDerivative{false};  ///< Use second difference v[t] - 2*v[t-1] + v[t-2].
    bool slope           {false};  ///< Use OLS slope over a sliding window (slope_window samples).
    int  slopeWindow     {15};     ///< Window length in samples for OLS slope estimation.
};

/**
 * @brief k-means configuration for the clustering pipeline.
 */
struct KMeansClusteringConfig {
    int                      k     {0};          ///< Number of clusters. 0 = auto via silhouette.
    int                      kMin  {2};          ///< Lower bound for auto k selection.
    int                      kMax  {10};         ///< Upper bound for auto k selection.
    int                      maxIter{300};       ///< Maximum iterations per run.
    int                      nInit  {10};        ///< Number of random restarts.
    double                   tol    {1.0e-4};    ///< Centroid shift convergence criterion.
    std::string              init   {"kmeans++"}; ///< Initialisation: "kmeans++" | "random"
    std::vector<std::string> labels {};          ///< User-defined label names (empty = auto).
};

/**
 * @brief DBSCAN configuration for the clustering pipeline.
 */
struct DbscanClusteringConfig {
    double      eps    {0.0};         ///< Neighbourhood radius in z-score space. 0 = auto via k-NN elbow.
    int         minPts {5};           ///< Minimum points for a core point.
    std::string metric {"euclidean"}; ///< Distance metric: "euclidean" | "manhattan"
};

/**
 * @brief Outlier reporting settings for the clustering pipeline.
 *
 * When enabled, DBSCAN noise points (label = -1) are flagged as outliers
 * in the flags CSV and reported in the protocol.
 */
struct ClusteringOutlierConfig {
    bool enabled {false}; ///< Flag DBSCAN noise points as outliers in CSV output.
};

// ClusteringFeatureConfig, KMeansClusteringConfig, DbscanClusteringConfig,
// ClusteringOutlierConfig defined above (GCC 13 pattern).

/**
 * @brief Top-level configuration for the loki_clustering pipeline.
 */
struct ClusteringConfig {
    std::string              method          {"kmeans"}; ///< "kmeans" | "dbscan"
    std::string              gapFillStrategy {"linear"}; ///< Gap fill before feature extraction.
    int                      gapFillMaxLength{0};
    ClusteringFeatureConfig  features        {};
    KMeansClusteringConfig   kmeans          {};
    DbscanClusteringConfig   dbscan          {};
    ClusteringOutlierConfig  outlier         {};
    double                   significanceLevel{0.05};
};

// -----------------------------------------------------------------------------
//  SimulateConfig  (sub-configs defined outside to avoid GCC 13 aggregate-init bug)
// -----------------------------------------------------------------------------

/**
 * @brief Outlier injection settings for synthetic simulation.
 */
struct SimulateInjectOutliersConfig {
    bool   enabled   = false;
    double fraction  = 0.01;   ///< Fraction of samples to perturb.
    double magnitude = 5.0;    ///< Shift magnitude in units of sigma.
};

/**
 * @brief Gap injection settings for synthetic simulation.
 */
struct SimulateInjectGapsConfig {
    bool enabled   = false;
    int  nGaps     = 5;    ///< Number of gap regions to inject.
    int  maxLength = 10;   ///< Maximum gap length in samples.
};

/**
 * @brief Mean shift injection settings for synthetic simulation.
 */
struct SimulateInjectShiftsConfig {
    bool   enabled   = false;
    int    nShifts   = 2;    ///< Number of step changes to inject.
    double magnitude = 1.0;  ///< Shift magnitude (applied with random sign).
};

/**
 * @brief ARIMA/AR model parameters for synthetic generation.
 */
struct SimulateArimaConfig {
    int    p     = 1;    ///< AR order.
    int    d     = 0;    ///< Differencing order.
    int    q     = 0;    ///< MA order.
    double sigma = 1.0;  ///< Innovation standard deviation.
};

/**
 * @brief Kalman state-space model parameters for synthetic generation.
 */
struct SimulateKalmanConfig {
    std::string model = "local_level";  ///< "local_level"|"local_trend"|"constant_velocity"
    double      Q     = 0.001;          ///< Process noise variance.
    double      R     = 0.01;           ///< Observation noise variance.
};

/**
 * @brief Top-level configuration for the loki_simulate pipeline.
 */
struct SimulateConfig {
    std::string mode             = "synthetic";  ///< "synthetic" | "bootstrap"
    std::string model            = "arima";      ///< "arima" | "ar" | "kalman"
    int         n                = 1000;         ///< Series length to generate.
    uint64_t    seed             = 42;           ///< RNG seed (0 = random).
    int         nSimulations     = 100;          ///< Number of simulations / bootstrap replicas.
    std::string gapFillStrategy  = "linear";     ///< Gap fill before bootstrap fitting.
    int         gapFillMaxLength = 0;            ///< Max gap length to fill (0 = unlimited).
    std::string bootstrapMethod  = "block";      ///< "percentile" | "bca" | "block"
    double      confidenceLevel  = 0.95;         ///< CI confidence level.
    double      significanceLevel = 0.05;        ///< Significance level for diagnostics.

    SimulateArimaConfig          arima          {};
    SimulateKalmanConfig         kalman         {};
    SimulateInjectOutliersConfig injectOutliers {};
    SimulateInjectGapsConfig     injectGaps     {};
    SimulateInjectShiftsConfig   injectShifts   {};
};

// -----------------------------------------------------------------------------
//  EvtConfig  (sub-configs defined outside to avoid GCC 13 aggregate-init bug)
// -----------------------------------------------------------------------------

/**
 * @brief Deseasonalization settings for the EVT pipeline.
 *
 * When enabled, the seasonal component is subtracted before EVT analysis.
 * Return levels are then in units of residuals (deviations from seasonal mean).
 * strategy: "none" | "moving_average" | "median_year"
 */
struct EvtDeseasonalizationConfig {
    bool        enabled            = false;
    std::string strategy           = "median_year"; ///< "none" | "moving_average" | "median_year"
    int         maWindowSize       = 1461;          ///< MA window in samples (moving_average only).
    int         medianYearMinYears = 5;             ///< Min years for MedianYearSeries slot.
};

/**
 * @brief Threshold selection settings for the EVT pipeline.
 */
struct EvtThresholdConfig {
    bool        autoSelect     = true;
    std::string method         = "mean_excess"; ///< "mean_excess" | "manual"
    double      value          = 0.0;           ///< Manual threshold value.
    int         minExceedances = 30;            ///< Min exceedances per candidate.
    int         nCandidates    = 50;            ///< Grid size for auto selection.
};
 
/**
 * @brief Confidence interval settings for the EVT pipeline.
 */
struct EvtCiConfig {
    bool        enabled                 = true;
    std::string method                  = "profile_likelihood";
    ///< "profile_likelihood" | "delta" | "bootstrap"
    int         nBootstrap              = 1000;
    int         maxExceedancesBootstrap = 10000; ///< Subsample limit for bootstrap CI.
};
 
/**
 * @brief Block maxima settings for the EVT pipeline.
 */
struct EvtBlockMaximaConfig {
    int blockSize = 1461; ///< Samples per block (1461 = 1 year at 6-hour resolution).
};
 
// EvtThresholdConfig, EvtCiConfig, EvtBlockMaximaConfig defined above (GCC 13 pattern).
 
/**
 * @brief Top-level configuration for the loki_evt pipeline.
 */
struct EvtConfig {
    std::string          method            = "pot";
    ///< "pot" | "block_maxima" | "both"
    std::string          timeUnit          = "hours";
    ///< "seconds" | "minutes" | "hours" | "days" | "years"
    std::vector<double>  returnPeriods     = {10.0, 100.0, 1000.0, 1.0e6, 1.0e8};
    double               confidenceLevel   = 0.95;
    double               significanceLevel = 0.05;
    std::string          gapFillStrategy   = "linear";
    int                  gapFillMaxLength  = 0;
    EvtThresholdConfig   threshold         {};
    EvtCiConfig          ci                {};
    EvtBlockMaximaConfig blockMaxima       {};
    EvtDeseasonalizationConfig deseasonalization {};
};

// -----------------------------------------------------------------------------
//  KrigingConfig  (sub-configs defined outside to avoid GCC 13 aggregate-init bug)
// -----------------------------------------------------------------------------
 
/**
 * @brief Describes a single station entry for spatial Kriging.
 *
 * Used only when KrigingConfig::mode = "spatial" or "space_time".
 * Not used in temporal Kriging.
 *
 * PLACEHOLDER -- spatial Kriging is not yet implemented.
 * Spatial coordinates are expected in the same unit system as the data
 * (e.g. decimal degrees for GNSS networks, metres for local surveys).
 */
struct KrigingSpatialStation {
    std::string file = "";   ///< Input file path (relative to INPUT/).
    double      x    = 0.0; ///< Spatial coordinate X (e.g. longitude / easting).
    double      y    = 0.0; ///< Spatial coordinate Y (e.g. latitude  / northing).
};
 
/**
 * @brief Variogram model fitting configuration.
 *
 * The empirical semi-variance is computed from observation pairs binned
 * by lag distance (temporal: days; spatial: coordinate units).
 * A theoretical model is then fitted via weighted least squares (WLS),
 * with weights proportional to the number of pairs per bin.
 *
 * Supported theoretical models:
 *   "spherical"    -- bounded, most commonly used in practice
 *   "exponential"  -- unbounded sill approach, lighter tail than Gaussian
 *   "gaussian"     -- smooth parabolic behaviour near origin (differentiable)
 *   "power"        -- unbounded, suitable for intrinsic processes (no sill)
 *   "nugget"       -- pure nugget (no spatial correlation); rarely useful alone
 *
 * FUTURE: anisotropic variogram (directional gamma(h, theta)) for space-time.
 */
struct KrigingVariogramConfig {
    std::string model    = "spherical"; ///< Theoretical model name (see above).
    int         nLagBins = 20;          ///< Number of equally-spaced lag bins.
    double      maxLag   = 0.0;         ///< Max lag for binning. 0 = auto (half range).
    double      nugget   = 0.0;         ///< Initial nugget for WLS (0 = estimate from data).
    double      sill     = 0.0;         ///< Initial sill   for WLS (0 = estimate from data).
    double      range    = 0.0;         ///< Initial range  for WLS (0 = estimate from data).
};
 
/**
 * @brief Configuration for Kriging prediction at arbitrary target points.
 *
 * In temporal mode, targets are specified as MJD values or as a uniform
 * forecast horizon beyond the last observation.
 *
 * When prediction.enabled = false, only the observation grid is interpolated
 * (useful as a gap-fill alternative).
 *
 * FUTURE: in spatial mode, targets will be (x, y) coordinate pairs.
 */
struct KrigingPredictionConfig {
    bool                enabled     = false; ///< Enable prediction beyond observation grid.
    std::vector<double> targetMjd   = {};    ///< Explicit MJD targets (optional).
    double              horizonDays = 0.0;   ///< Forecast horizon in days (0 = disabled).
    int                 nSteps      = 10;    ///< Uniform steps within horizon.
};
 
/**
 * @brief Top-level configuration for the loki_kriging pipeline.
 *
 * Kriging mode:
 *   "temporal"   -- 1-D Kriging in time (h = |t_i - t_j| in MJD days).
 *                   Implemented in v1. Suitable for gap filling, interpolation,
 *                   and short-range prediction on a single station time series.
 *   "spatial"    -- 2-D Kriging over a network of stations (h = Euclidean dist).
 *                   PLACEHOLDER: structure prepared, not yet implemented.
 *   "space_time" -- Combined spatio-temporal Kriging.
 *                   PLACEHOLDER: design reserved for future implementation.
 *
 * Kriging method:
 *   "simple"    -- known constant mean (mu = knownMean).
 *   "ordinary"  -- unknown local mean, sum-of-weights = 1 constraint. DEFAULT.
 *   "universal" -- mean is a polynomial trend of degree trendDegree.
 *                  Drift functions are powers of time: {1, t, t^2, ...}.
 */
struct KrigingConfig {
    std::string mode              = "temporal";  ///< "temporal"|"spatial"|"space_time"
    std::string method            = "ordinary";  ///< "simple"|"ordinary"|"universal"
    std::string gapFillStrategy   = "linear";    ///< Pre-processing gap fill strategy.
    int         gapFillMaxLength  = 0;           ///< Max gap length (0 = unlimited).
    double      knownMean         = 0.0;         ///< Simple Kriging: assumed global mean.
    int         trendDegree       = 1;           ///< Universal Kriging: polynomial degree.
    bool        crossValidate     = true;        ///< Run leave-one-out cross-validation.
    double      confidenceLevel   = 0.95;        ///< CI confidence level.
    double      significanceLevel = 0.05;        ///< Significance level for diagnostics.
 
    KrigingVariogramConfig    variogram  {};
    KrigingPredictionConfig   prediction {};
 
    // -- Spatial mode (PLACEHOLDER -- not yet implemented) --------------------
    // These fields are parsed and stored but ignored in temporal mode.
    // Future spatial implementation will use them to load and register stations.
    std::vector<KrigingSpatialStation> stations {}; ///< Station list (spatial mode only).
};

// -----------------------------------------------------------------------------
//  SplineConfig  (sub-configs defined outside to avoid GCC 13 aggregate-init bug)
// -----------------------------------------------------------------------------

/**
 * @brief NURBS placeholder configuration.
 *
 * NURBS (Non-Uniform Rational B-Splines) are reserved for future 2D/3D
 * spatial use cases (trajectory fitting, surface fitting). For 1D scalar
 * time series, rational weights have no physical motivation, so NURBS is
 * not implemented. The struct is present to allow JSON parsing without errors.
 */
struct NurbsConfig {
    int degree = 3;  ///< Degree placeholder (not used in v1).
};

/**
 * @brief Configuration for B-spline approximation.
 *
 * Controls the LSQ B-spline fitting and cross-validation behaviour.
 *
 * Fit modes:
 *   "approximation"       -- LSQ fit with nCtrl < nObs. The primary use case.
 *                            nCtrl controls smoothing: fewer = smoother.
 *   "exact_interpolation" -- nCtrl == nObs; passes through all data points.
 *                            Note: ill-conditioned for large nObs (> exactInterpolationMaxN).
 *                            Use only for small series where interpolation is the goal.
 *
 * Knot placement:
 *   "uniform"      -- interior knots equally spaced in [0,1]. Default for
 *                     uniformly-sampled sensor data.
 *   "chord_length" -- Hartley-Judd averaging; denser knots in regions with
 *                     rapid signal change. Automatically activated when the
 *                     pipeline detects non-uniform sampling (coefficient of
 *                     variation of timestep > 0.1).
 *
 * Control point selection:
 *   nControlPoints = 0  -- automatic via k-fold cross-validation over
 *                          [nControlMin, nControlMax].
 *   nControlPoints > 0  -- manual override; CV is skipped.
 */
struct BSplineConfig {
    int         degree                = 3;               ///< Polynomial degree (1-5). Default cubic.
    std::string fitMode               = "approximation"; ///< "approximation" | "exact_interpolation"
    int         nControlPoints        = 0;               ///< 0 = auto via CV. Manual > 0 skips CV.
    int         nControlMin           = 5;               ///< CV search lower bound.
    int         nControlMax           = 0;               ///< 0 = auto: min(n/5, 200).
    std::string knotPlacement         = "uniform";       ///< "uniform" | "chord_length"
    int         cvFolds               = 5;               ///< k-fold CV folds (2-20).
    int         exactInterpolationMaxN = 2000;           ///< Max nObs allowed in exact_interpolation mode.
};

/**
 * @brief Top-level configuration for the loki_spline pipeline.
 *
 * method:
 *   "bspline" -- B-spline LSQ approximation (implemented).
 *   "nurbs"   -- PLACEHOLDER; throws AlgorithmException if requested.
 */
struct SplineConfig {
    std::string   method            = "bspline";  ///< "bspline" | "nurbs" (placeholder)
    std::string   gapFillStrategy   = "linear";   ///< Pre-processing gap fill: "linear" | "spline" | "none"
    int           gapFillMaxLength  = 0;          ///< Max gap fill length in samples (0 = unlimited).
    double        confidenceLevel   = 0.95;       ///< CI level for the overlay plot.
    double        significanceLevel = 0.05;       ///< Significance level for residual diagnostics.
    BSplineConfig bspline           {};
    NurbsConfig   nurbs             {};           ///< Placeholder, not yet implemented.
};

/**
 * @brief Input configuration for the loki_spatial loader.
 *
 * Replaces the generic InputConfig for spatial data files.
 *
 * commentPrefix: lines starting with this string are treated as comments.
 *   Accepted values: "#", "%", "!", "//", ";", "*"
 *
 * delimiter: single character separating columns.
 *   Use ' ' (space) to split on any whitespace sequence (most common).
 *
 * xColumn / yColumn: 0-based column indices for the X and Y coordinates.
 *
 * valueColumns: 0-based indices of columns to interpolate.
 *   Empty vector = all columns except xColumn and yColumn.
 *
 * noDataValue / noDataTolerance: observations with
 *   |value - noDataValue| <= noDataTolerance are skipped for that variable.
 *
 * coordinateUnit: informational only ("m", "km", "deg", "rad", "").
 *   No transformation is applied. For LLA in small regions, treat as
 *   Cartesian. For geodetic accuracy, project first with loki_geodesy.
 */
struct SpatialInputConfig {
    std::string          file             = "";
    char                 delimiter        = ' ';
    std::string          commentPrefix    = "#";
    int                  xColumn          = 0;
    int                  yColumn          = 1;
    std::vector<int>     valueColumns     = {};
    double               noDataValue      = -999.0;
    double               noDataTolerance  = 0.01;
    std::string          coordinateUnit   = "";
};

// -- SpatialConfig sub-configs (outside structs -- GCC 13 rule) ---------------

/**
 * @brief Grid output configuration for loki_spatial.
 *
 * resolutionX / resolutionY = 0.0 -> auto (median nearest-neighbour distance / 2).
 * xMin == xMax == yMin == yMax == 0.0 -> auto (data bounds + 1-cell padding).
 */
struct SpatialGridConfig {
    double resolutionX = 0.0; ///< Grid spacing in X (0 = auto).
    double resolutionY = 0.0; ///< Grid spacing in Y (0 = auto, same as X).
    double xMin = 0.0;        ///< Grid X minimum (0 = auto from data).
    double xMax = 0.0;        ///< Grid X maximum (0 = auto from data).
    double yMin = 0.0;        ///< Grid Y minimum (0 = auto from data).
    double yMax = 0.0;        ///< Grid Y maximum (0 = auto from data).
};

/**
 * @brief IDW configuration.
 */
struct SpatialIdwConfig {
    double power = 2.0; ///< Distance decay exponent. Typical [1, 3].
};

/**
 * @brief RBF configuration.
 *
 * kernel: "multiquadric" | "inverse_multiquadric" | "gaussian" |
 *         "thin_plate_spline" (default) | "cubic"
 * epsilon = 0.0 -> auto: 1 / (sqrt(n) * medianNNdist).
 */
struct SpatialRbfConfig {
    std::string kernel  = "thin_plate_spline"; ///< RBF kernel type.
    double      epsilon = 0.0;                  ///< Shape parameter (0 = auto).
};

/**
 * @brief Tensor product B-spline surface configuration.
 */
struct SpatialBSplineSurfaceConfig {
    int         degreeU       = 3;        ///< B-spline degree in U (x) direction.
    int         degreeV       = 3;        ///< B-spline degree in V (y) direction.
    int         nCtrlU        = 6;        ///< Control points in U.
    int         nCtrlV        = 6;        ///< Control points in V.
    std::string knotPlacement = "uniform"; ///< "uniform" | "chord_length"
};

/**
 * @brief Kriging configuration for spatial mode.
 *
 * Reuses KrigingVariogramConfig for variogram settings.
 */
struct SpatialKrigingSubConfig {
    std::string            method      = "ordinary"; ///< "simple"|"ordinary"|"universal"
    double                 knownMean   = 0.0;         ///< Simple Kriging known mean.
    int                    trendDegree = 1;            ///< Universal Kriging degree (1 or 2).
    KrigingVariogramConfig variogram   {};             ///< Variogram fitting config.
};

/**
 * @brief Top-level configuration for the loki_spatial pipeline.
 *
 * method:
 *   "kriging"          -- Spatial Ordinary/Simple/Universal Kriging.
 *   "idw"              -- Inverse Distance Weighting.
 *   "rbf"              -- Radial Basis Function interpolation.
 *   "natural_neighbor" -- Sibson Natural Neighbor interpolation.
 *   "bspline_surface"  -- Tensor product B-spline surface.
 *   "nurbs"            -- PLACEHOLDER; throws AlgorithmException.
 */
struct SpatialConfig {
    std::string               method          = "kriging"; ///< Interpolation method.
    bool                      crossValidate   = true;       ///< LOO cross-validation.
    double                    confidenceLevel = 0.95;       ///< CI level (Kriging only).

    SpatialInputConfig        input           {};
    SpatialGridConfig         grid            {};
    SpatialKrigingSubConfig   kriging         {};
    SpatialIdwConfig          idw             {};
    SpatialRbfConfig          rbf             {};
    SpatialBSplineSurfaceConfig bsplineSurface {};
};

// -- GeodesyConfig sub-configs (outside struct -- GCC 13 aggregate-init rule) -
 
struct GeodesyEnuOriginConfig {
    double lat{ 0.0 };   ///< ENU origin latitude [deg]
    double lon{ 0.0 };   ///< ENU origin longitude [deg]
    double h  { 0.0 };   ///< ENU origin height [m]
};
 
struct GeodesyInputConfig {
    std::string file;                      ///< Input data file path (relative to INPUT/)
    std::string delimiter{ ";" };          ///< Column delimiter
    std::string coordSystem{ "ecef" };     ///< "ecef" | "geod" | "sphere" | "enu"
    int         stateSize{ 3 };            ///< 3 (pos only) or 6 (pos + velocity)
    bool        hasCovarariance{ false };  ///< True if file contains covariance columns
};
 
struct GeodesyConfig {
    std::string            task{ "transform" };   ///< "transform" | "distance" | "monte_carlo"
    std::string            outputSystem{ "geod" };///< Output coordinate system
    std::string            ellipsoid{ "WGS84" };  ///< Ellipsoid model name
    std::string            refBody{ "ellipsoid" };///< "ellipsoid" | "sphere"
    std::string            distanceMethod{ "vincenty" }; ///< "vincenty" | "haversine"
    int                    mcSamples{ 1000 };     ///< Monte Carlo sample count
    double                 mcTolerance{ 0.05 };   ///< MC relative tolerance
    double                 confidenceLevel{ 0.95 };
    GeodesyEnuOriginConfig enuOrigin{};
    GeodesyInputConfig     input{};
};

// -----------------------------------------------------------------------------
//  MultivariateConfig  (sub-configs defined outside to avoid GCC 13 aggregate-init bug)
// -----------------------------------------------------------------------------

/**
 * @brief Configuration for Mahalanobis multivariate outlier detection.
 */
struct MultivariateMahalanobisConfig {
    bool   enabled          {false}; ///< Enable Mahalanobis outlier detection.
    bool   robust           {true};  ///< Use MCD robust estimator (recommended).
    double significanceLevel{0.05};  ///< Chi^2 threshold significance level.
};

/**
 * @brief Configuration for one-way MANOVA.
 */
struct MultivariateManovaConfig {
    bool        enabled          {false};   ///< Enable MANOVA.
    std::string groupsColumn     {"group"}; ///< Channel name carrying group labels.
    double      significanceLevel{0.05};    ///< Significance level for all tests.
};

/**
 * @brief Per-file input specification for the multivariate pipeline.
 *
 * Each file entry describes one source file with its own format, delimiter,
 * comment character, time format, and selected value columns.
 * The Loader is called once per entry using a per-file InputConfig derived
 * from these fields.
 */
struct MultivariateFileConfig {
    std::string      path        {};          ///< Path relative to INPUT/.
    std::vector<int> columns     {};          ///< 1-based value column indices to load.
    std::string      timeFormat  {"mjd"};     ///< "mjd"|"utc"|"gps_total_seconds"|"gps_week_sow"|"unix"|"index"
    std::vector<int> timeColumns {0};         ///< Field indices forming the time token.
    std::string      delimiter   {" "};       ///< Single character or "\t" for tab.
    char             commentChar {'%'};       ///< Lines starting with this char are skipped.
};

/**
 * @brief Synchronisation settings for assembling multiple time series.
 *
 * sync_strategy:
 *   "inner" -- keep only timestamps present in ALL channels (default).
 *   "outer" -- keep all timestamps; missing entries filled by GapFiller.
 *
 * sync_tolerance_seconds: two timestamps within this window are treated
 * as identical. Useful when files store time at slightly different precision.
 */
struct MultivariateInputConfig {
    std::vector<MultivariateFileConfig> files;
    std::string syncStrategy          {"inner"}; ///< "inner" | "outer"
    double      syncToleranceSeconds  {1.0};     ///< Tolerance in seconds for timestamp matching.
};

/**
 * @brief Preprocessing settings applied by MultivariateAssembler.
 *
 * standardize: subtract mean and divide by std dev per channel before
 * any analysis. Recommended for PCA and methods sensitive to scale.
 *
 * Gap filling is applied per-channel after synchronisation. Uses
 * GapFiller::Strategy::LINEAR by default. SPLINE is not recommended
 * (Runge phenomenon for multivariate outlier replacement).
 */
struct MultivariatePreprocessingConfig {
    bool        standardize     {true};     ///< Zero-mean unit-variance scaling per channel.
    bool        applyGapFilling {true};     ///< Apply GapFiller before assembling matrix.
    std::string gapStrategy     {"linear"}; ///< GapFiller strategy: "linear"|"forward_fill"|"mean"|"none"
    std::size_t maxFillLength   {0};        ///< Max gap length to fill (0 = unlimited).
};

/**
 * @brief Configuration for the cross-correlation function (CCF) matrix.
 *
 * Computes the pairwise CCF for all channel pairs at lags [-max_lag, +max_lag].
 * Outputs a heatmap image and a CSV with peak lag and peak correlation per pair.
 */
struct MultivariateCcfConfig {
    bool   enabled           {true};  ///< Enable CCF matrix analysis.
    int    maxLag            {100};   ///< Maximum lag in samples.
    double significanceLevel {0.05};  ///< Threshold for marking significant correlations.
};

/**
 * @brief Configuration for Principal Component Analysis.
 *
 * Uses SVD-based PCA (never normal equations). Operates on the
 * (optionally standardized) data matrix X (n x p).
 *
 * n_components = 0: auto-select components that explain variance_threshold
 * of total variance (e.g. 0.95 keeps components up to 95% cumulative variance).
 *
 * n_components > 0: manual override; variance_threshold is ignored.
 *
 * use_randomized_svd: activates Halko et al. (2011) randomized SVD for large
 * matrices (p >> 100 or n >> 10000). Uses existing loki_core randomizedSvd.
 */
struct MultivariatePcaConfig {
    bool   enabled                   {true};   ///< Enable PCA.
    int    nComponents               {0};      ///< 0 = auto via variance_threshold.
    double varianceThreshold         {0.95};   ///< Cumulative variance target (auto mode).
    bool   useRandomizedSvd          {false};  ///< Use randomized SVD for large matrices.
    int    randomizedSvdOversampling {10};     ///< Extra columns for randomized SVD accuracy.
};

/**
 * @brief Configuration for Multivariate SSA (MSSA).
 *
 * MSSA extends SSA to N simultaneous channels. The trajectory matrix
 * has shape (n - L + 1) x (L * p) where L = window and p = channels.
 * Reuses loki_core embedMatrix and randomizedSvd primitives.
 *
 * window: embedding window length in samples (not days/seconds).
 * n_components: number of leading eigentriples to reconstruct.
 */
struct MultivariateMssaConfig {
    bool   enabled          {false};  ///< Enable MSSA.
    int    window           {1461};   ///< Embedding window in samples.
    int    nComponents      {6};      ///< Number of components to reconstruct.
    bool   useRandomizedSvd {false};  ///< Use randomized SVD for large trajectory matrices.
};

/**
 * @brief Configuration for Vector Autoregression (VAR) and Granger causality.
 *
 * order_criterion: information criterion for automatic lag order selection.
 *   "aic"  -- Akaike Information Criterion (default, less conservative).
 *   "bic"  -- Bayesian Information Criterion (more conservative).
 *   "hqc"  -- Hannan-Quinn Criterion.
 *
 * granger: if true, performs pairwise Granger F-tests for all channel pairs.
 * granger_significance_level: threshold for reporting significant causal links.
 */
struct MultivariateVarConfig {
    bool        enabled                  {true};   ///< Enable VAR model fitting.
    int         maxOrder                 {10};     ///< Maximum lag order for search.
    std::string orderCriterion           {"aic"};  ///< "aic" | "bic" | "hqc"
    bool        granger                  {true};   ///< Run pairwise Granger F-tests.
    double      grangerSignificanceLevel {0.05};   ///< Significance level for Granger tests.
};

/**
 * @brief Configuration for Factor Analysis with optional rotation.
 *
 * rotation: "varimax" (default) or "none".
 * Varimax maximises variance of squared loadings per factor,
 * producing a simpler, more interpretable structure.
 */
struct MultivariateFactorConfig {
    bool        enabled   {false};      ///< Enable Factor Analysis.
    int         nFactors  {3};          ///< Number of latent factors to extract.
    std::string rotation  {"varimax"};  ///< Rotation method: "varimax" | "none"
    int         maxIter   {1000};       ///< Maximum iterations for rotation algorithm.
    double      tolerance {1.0e-6};     ///< Convergence tolerance.
};

/**
 * @brief Configuration for Canonical Correlation Analysis (CCA).
 *
 * group_x / group_y: 0-based channel indices forming the two variable sets.
 * n_components = 0: all canonical pairs (min(|X|, |Y|)).
 * n_components > 0: keep only the first n pairs.
 */
struct MultivariateCcaConfig {
    bool             enabled     {false};  ///< Enable CCA.
    std::vector<int> groupX      {};       ///< Channel indices for variable set X.
    std::vector<int> groupY      {};       ///< Channel indices for variable set Y.
    int              nComponents {0};      ///< 0 = all pairs; > 0 = first n pairs.
};

/**
 * @brief Configuration for Linear / Quadratic Discriminant Analysis.
 *
 * Requires a group label column in the input data. The groups_column
 * specifies the name (or 1-based index) of this column.
 * use_qda: false = LDA (pooled covariance), true = QDA (per-class covariance).
 */
struct MultivariateLdaConfig {
    bool        enabled      {false};    ///< Enable LDA/QDA.
    std::string groupsColumn {"group"};  ///< Column name or 1-based index carrying group labels.
    bool        useQda       {false};    ///< false = LDA, true = QDA.
};


/**
 * @brief Top-level configuration for the loki_multivariate pipeline.
 */
struct MultivariateConfig {
    MultivariateInputConfig          input          {};
    MultivariatePreprocessingConfig  preprocessing  {};
    MultivariateCcfConfig            ccf            {};
    MultivariatePcaConfig            pca            {};
    MultivariateMssaConfig           mssa           {};
    MultivariateVarConfig            var_           {};  ///< Named var_ to avoid clash with C++ keyword.
    MultivariateFactorConfig         factor         {};
    MultivariateCcaConfig            cca            {};
    MultivariateLdaConfig            lda            {};
    MultivariateMahalanobisConfig    mahalanobis    {};
    MultivariateManovaConfig         manova         {};
};

// -- GnssConfig sub-configs (outside struct -- GCC 13 aggregate-init rule) ----
 
/**
 * @brief SPP solver configuration.
 */
struct GnssSppConfig {
    bool        enabled                {false};
    int         maxIterations          {20};
    double      convergenceThresholdM  {0.01};
    std::string weighting              {"elevation"}; ///< "elevation" | "uniform"
};
 
/**
 * @brief Atmospheric and physical correction switches.
 *
 * relativistic: removed -- satellite clock relativistic correction (dtr) is
 * always active inside KeplerOrbit::_keplerPropagate(). It cannot be disabled.
 */
struct GnssCorrectionsConfig {
    std::string ionosphere   {"klobuchar"};    ///< "klobuchar" | "ionex" | "none"
    std::string troposphere  {"saastamoinen"}; ///< "saastamoinen" | "vmf3" | "none"
    bool        sagnac       {true};
    bool        solidTides   {false};
    bool        oceanLoading {false};  ///< PPP only -- requires BLQ file
    bool        phaseWindup  {false};  ///< PPP only -- carrier phase
    bool        pcoPcv       {false};  ///< PPP only -- requires ANTEX
};
 
/**
 * @brief PPP solver configuration.
 */
struct GnssPppConfig {
    bool        enabled               {false};
    std::string sp3File               {};
    std::string clkFile               {};
    std::string antexFile             {};
    std::string vmf3File              {};
    std::string oceanLoadingBlq       {};
    std::string osbFile               {};       ///< OSB BIAS-SINEX file (CODE.OSB, for C1C->C1W correction).
    bool        ifCombination         {true};   ///< Use ionosphere-free combination (always true for PPP).
    bool        ambiguityResolution   {false};  ///< PPP-AR (requires OSB/FCB products, not yet implemented).
    int         maxIterations         {20};
    double      convergenceThresholdM {0.001};
};
 
/**
 * @brief GNSS product download configuration (loki_gnss --download).
 *
 * The same data directory is used to look up products when a file path
 * (nav_file, obs_file, ppp.sp3_file, ...) is left empty in the config.
 */
struct GnssDownloadConfig {
    std::string dataDir   {};  ///< Absolute data directory (default <workspace>/INPUT/GNSS/gnss_data).
    std::string stationId {};  ///< 9-char RINEX 3 station ID (e.g. GOPE00CZE). Empty = auto-detect.
    std::vector<std::string> products {};  ///< Products to download. Empty = chosen by task.
    std::vector<std::string> orbitProducts {"COD0MGXFIN", "COD0OPSFIN", "IGS0OPSFIN"}; ///< SP3+CLK sources in priority order.
    bool        overwrite {false};  ///< Re-download files that already exist.
    int         stallTimeoutS {60}; ///< Abort a transfer when no data arrives for this many seconds.
};

/**
 * @brief Kinematic mode configuration.
 * Used when mode = "kinematic" (vehicle, drone, vessel).
 */
struct GnssKinematicConfig {
    double processNoisePosM2s  {0.0};    ///< Extra position random walk on top of the velocity model [m^2/s]
    double processNoiseVelM2s3 {1.0};    ///< Velocity random walk [m^2/s^3] (acceleration noise)
    double processNoiseClkM2s  {1.0e4}; ///< Clock process noise [m^2/s]
    std::string filterDirection {"combined"}; ///< "combined" (forward + backward) | "forward"
    double convergedSigmaM     {0.10};   ///< Epoch is converged when the 3D position sigma is below [m]
    double maxGapS             {5.0};    ///< Longer data gap restarts position and ambiguities [s]
    double antennaHeightM      {0.0};    ///< Antenna above the reported point, e.g. rail head [m]; 0 = RINEX header
    bool   outputTrajectory    {true};   ///< Export trajectory CSV
    bool   mapVisualization    {false};  ///< Export trajectory as GeoJSON
};
 
/**
 * @brief RTK / Double-Difference configuration (post-processing).
 */
struct GnssRtkConfig {
    bool        enabled        {false};
    std::string baseObsFile    {};        ///< Base station OBS RINEX
    double      baseX          {0.0};     ///< Base station ECEF X [m]
    double      baseY          {0.0};
    double      baseZ          {0.0};
    std::string baseSource     {};        ///< e.g. "ITRF2020"
    int         maxIterations  {20};
    double      convergenceThresholdM {0.001};
};
 
/**
 * @brief Quality control and integrity configuration.
 */
struct GnssQualityConfig {
    bool raim      {false};
    bool residuals {false};
    bool dop       {false};
};
 
/**
 * @brief Known reference position for accuracy assessment.
 */
struct GnssReferencePositionConfig {
    bool        enabled {false};
    double      x       {0.0};
    double      y       {0.0};
    double      z       {0.0};
    std::string source  {};
};
 
/**
 * @brief Per-method figure enable/disable flags.
 *
 * Observation-level plots (satcount, elevation, skyplot) are independent
 * of the positioning method and live at the top level.
 * Method-specific plots are grouped under their solver (spp, ppp, rtk).
 */
struct GnssFiguresSppConfig {
    bool clockbias       {true};
    bool residuals       {true};
    bool isb             {true};
    bool positionEcef    {false};  ///< Raw ECEF X/Y/Z -- usually not needed
    bool positionError   {true};   ///< dX/dY/dZ vs reference
    bool positionScatter {true};   ///< Horizontal scatter dE vs dN
};
 
struct GnssFiguresPppConfig {
    bool positionError   {true};
    bool troposphere     {true};
    bool ambiguity       {true};
    bool clockBias       {true};
};
 
struct GnssFiguresRtkConfig {
    bool positionError   {true};
    bool baselineLength  {true};
};
 
struct GnssFiguresConfig {
    // Observation-level (always available after parse)
    bool satcount        {true};
    bool elevation       {true};
    bool skyplotConstellation {true};   ///< Skyplot coloured by constellation
    bool skyplotPrn      {true};        ///< Skyplot coloured by PRN
    bool dop             {true};
 
    // Method-specific
    GnssFiguresSppConfig spp{};
    GnssFiguresPppConfig ppp{};
    GnssFiguresRtkConfig rtk{};
};
 
/**
 * @brief Input files of a day that follows gnss.year / gnss.doy.
 *
 * Not read from JSON: filled when the OBS files span more than one day.
 */
struct GnssDayInputs {
    int         year    {0};
    int         doy     {0};
    std::string navFile {};
    std::string sp3File {};
    std::string clkFile {};
};

/**
 * @brief Top-level configuration for the loki_gnss pipeline.
 *
 * task:
 *   "parse"          -- parse NAV+OBS, produce summary and observation plots.
 *   "spp"            -- Single Point Positioning (broadcast ephemeris).
 *   "ppp"            -- Precise Point Positioning (SP3+CLK+ANTEX).
 *   "ppp_ar"         -- PPP with Ambiguity Resolution.
 *   "rtk"            -- Double-difference post-processing (requires base OBS).
 *   "kinematic_spp"  -- Kinematic SPP via Kalman filter (vehicle/train).
 *   "kinematic_ppp"  -- Kinematic PPP via Kalman filter.
 *
 * mode:
 *   "static"    -- station fixed, average over full session.
 *   "kinematic" -- position changes each epoch (vehicle, train, drone).
 */
struct GnssConfig {
    std::string  task              {"parse"};
    std::string  mode              {"static"};  ///< "static" | "kinematic"
    std::string  station           {"UNKN"};
    int          year              {0};
    int          doy               {0};
    std::string  crx2rnxPath       {};
    std::string  navFile           {};
    std::string  obsFile           {};   ///< First OBS file (label for protocol and product lookup).
    std::vector<std::string> obsFiles{}; ///< All OBS files of the session (obs_file list or wildcard).
    std::vector<GnssDayInputs> extraDays{}; ///< Products of the following days, see GnssDayInputs.
    std::vector<std::string> constellations {"GPS", "GLONASS", "GALILEO", "BEIDOU"};
    double       elevationMaskDeg  {10.0};
 
    GnssSppConfig               spp             {};
    GnssPppConfig               ppp             {};
    GnssRtkConfig               rtk             {};
    GnssKinematicConfig         kinematic       {};
    GnssCorrectionsConfig       corrections     {};
    GnssQualityConfig           quality         {};
    GnssReferencePositionConfig referencePosition{};
    GnssFiguresConfig           figures         {};
    GnssDownloadConfig          download        {};
};

// -----------------------------------------------------------------------------
//  AppConfig
// -----------------------------------------------------------------------------

struct AppConfig {
    std::filesystem::path workspace;

    InputConfig         input;
    OutputConfig        output;
    PlotConfig          plots;
    HomogeneityConfig   homogeneity;
    StatsConfig         stats;
    OutlierConfig       outlier;
    FilterConfig        filter;
    RegressionConfig    regression;
    StationarityConfig  stationarity;
    ArimaConfig         arima;
    SsaConfig           ssa;
    DecompositionConfig decomposition;
    SpectralConfig      spectral;
    KalmanConfig        kalman;
    QcConfig            qc;
    ClusteringConfig    clustering;
    SimulateConfig      simulate;
    EvtConfig           evt;
    KrigingConfig       kriging;
    SplineConfig        spline;
    SpatialConfig       spatial;
    GeodesyConfig       geodesy;
    MultivariateConfig  multivariate;
    GnssConfig          gnss;
    
    std::filesystem::path logDir;
    std::filesystem::path csvDir;
    std::filesystem::path imgDir;
    std::filesystem::path protocolsDir;
};

} // namespace loki