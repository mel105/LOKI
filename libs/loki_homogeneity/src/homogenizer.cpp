#include <loki/homogeneity/homogenizer.hpp>
#include <loki/timeseries/medianYearSeries.hpp>
#include <loki/outlier/outlierCleaner.hpp>
#include <loki/outlier/iqrDetector.hpp>
#include <loki/outlier/madDetector.hpp>
#include <loki/outlier/zScoreDetector.hpp>
#include <loki/core/exceptions.hpp>
#include <loki/core/logger.hpp>

#include <cmath>
#include <memory>
#include <sstream>

using namespace loki;
using namespace loki::homogeneity;

// ----------------------------------------------------------------------------
//  Internal helpers
// ----------------------------------------------------------------------------

namespace {

std::unique_ptr<loki::outlier::OutlierDetector>
buildDetector(const OutlierConfig& cfg)
{
    const std::string& m = cfg.method;
    if (m == "iqr")
        return std::make_unique<loki::outlier::IqrDetector>(cfg.iqrMultiplier);
    if (m == "mad" || m == "mad_bounds")
        return std::make_unique<loki::outlier::MadDetector>(cfg.madMultiplier);
    if (m == "zscore")
        return std::make_unique<loki::outlier::ZScoreDetector>(cfg.zscoreThreshold);

    LOKI_WARNING("Homogenizer: unknown outlier method '" + m + "' -- falling back to 'mad'.");
    return std::make_unique<loki::outlier::MadDetector>(cfg.madMultiplier);
}

loki::outlier::OutlierCleaner::Config
buildCleanerConfig(const OutlierConfig& cfg)
{
    loki::outlier::OutlierCleaner::Config c;
    const std::string& rs = cfg.replacementStrategy;
    if      (rs == "forward_fill") { c.fillStrategy = GapFiller::Strategy::FORWARD_FILL; }
    else if (rs == "mean")         { c.fillStrategy = GapFiller::Strategy::MEAN;         }
    else if (rs == "spline")       { c.fillStrategy = GapFiller::Strategy::SPLINE;       }
    else                           { c.fillStrategy = GapFiller::Strategy::LINEAR;       }

    c.maxFillLength = static_cast<std::size_t>(std::max(0, cfg.maxFillLength));
    
    return c;
}

} // anonymous namespace

// ----------------------------------------------------------------------------
//  Homogenizer
// ----------------------------------------------------------------------------

Homogenizer::Homogenizer(Config cfg)
    : m_cfg{std::move(cfg)}
{}

Homogenizer::Result Homogenizer::process(const TimeSeries& input) const
{
    if (input.size() == 0) {
        throw DataException("Homogenizer::process: input series is empty.");
    }

    HomogenizerResult result;

    // ------------------------------------------------------------------
    // Step 1 -- Gap filling
    // ------------------------------------------------------------------
    TimeSeries working = input;

    if (m_cfg.applyGapFilling) {
        LOKI_INFO("Homogenizer: running GapFiller (strategy="
                  + std::to_string(static_cast<int>(m_cfg.gapFiller.strategy)) + ")");
        GapFiller filler{m_cfg.gapFiller};

        if (m_cfg.gapFiller.strategy == GapFiller::Strategy::MEDIAN_YEAR) {
            MedianYearSeries::Config mysCfg;
            mysCfg.minYears = m_cfg.medianYearMinYears;
            MedianYearSeries mys{working, mysCfg};
            working = filler.fill(working, [&mys](const ::TimeStamp& ts) {
                return mys.valueAt(ts);
            });
        } else {
            working = filler.fill(working);
        }
    }

    // ------------------------------------------------------------------
    // Step 2 -- Pre-deseasonalization outlier removal
    //
    // Operates on the raw (gap-filled) series. Purpose: remove only the
    // coarsest anomalies (sensor overflow, physically impossible values)
    // that would corrupt the seasonal profile construction in Step 3.
    //
    // Use a large mad_multiplier (>= 5.0) -- this pass must not remove
    // legitimate seasonal peaks, only values far outside any reasonable
    // physical range.
    //
    // clean(working) is called WITHOUT a seasonal vector: detection runs
    // on the original-scale values, no seasonal subtraction occurs here.
    // ------------------------------------------------------------------
    if (m_cfg.preOutlier.enabled) {
        LOKI_INFO("Homogenizer: pre-outlier removal (method="
                  + m_cfg.preOutlier.method
                  + ", multiplier=" + std::to_string(m_cfg.preOutlier.madMultiplier) + ")");

        auto detector   = buildDetector(m_cfg.preOutlier);
        auto cleanerCfg = buildCleanerConfig(m_cfg.preOutlier);
        loki::outlier::OutlierCleaner cleaner(cleanerCfg, *detector);

        // No seasonal argument -- detection on raw values only.
        auto cleanResult = cleaner.clean(working);

        result.preOutlierDetection = cleanResult.detection;
        result.preOutlierCleaned   = cleanResult.cleaned;
        working                    = cleanResult.cleaned;

        LOKI_INFO("Homogenizer: pre-outlier removed "
                  + std::to_string(cleanResult.detection.nOutliers) + " point(s).");
    } else {
        result.preOutlierCleaned = working;
    }

    // ------------------------------------------------------------------
    // Step 3 -- Deseasonalization
    //
    // Constructs the seasonal model from the pre-outlier-cleaned series
    // and subtracts it. Result: residuals centred near zero.
    // ------------------------------------------------------------------
    loki::Deseasonalizer deseasonalizer{m_cfg.deseasonalizer};
    loki::Deseasonalizer::Result deseasResult = [&]() {
        if (m_cfg.deseasonalizer.strategy == loki::Deseasonalizer::Strategy::MEDIAN_YEAR) {
            MedianYearSeries::Config mysCfg;
            mysCfg.minYears = m_cfg.medianYearMinYears;
            MedianYearSeries mys{working, mysCfg};
            return deseasonalizer.deseasonalize(working, [&mys](const ::TimeStamp& ts) {
                return mys.valueAt(ts);
            });
        }
        return deseasonalizer.deseasonalize(working);
    }();

    // Change point detection cannot handle NaN: a single NaN spoils every
    // segment mean. Fail here with a clear message instead.
    {
        std::size_t nanCount = 0;
        std::size_t firstNan = 0;
        for (std::size_t i = 0; i < deseasResult.residuals.size(); ++i) {
            if (std::isnan(deseasResult.residuals[i])) {
                if (nanCount == 0) firstNan = i;
                ++nanCount;
            }
        }
        if (nanCount > 0) {
            throw DataException(
                "Homogenizer: deseasonalization produced " + std::to_string(nanCount) +
                " NaN residual(s), first at " + working[firstNan].time.utcString() +
                ". Check the deseasonalization settings (e.g. median_year_min_years "
                "versus series length).");
        }
    }

    // Store seasonal for plotting -- do not recompute in main.
    result.seasonal = deseasResult.seasonal;

    LOKI_INFO("Homogenizer: deseasonalization complete ("
              + std::to_string(deseasResult.residuals.size()) + " residuals).");

    // ------------------------------------------------------------------
    // Step 4 -- Post-deseasonalization outlier removal
    //
    // deseasResult.series already contains residuals (seasonal removed).
    // We pass it to clean() WITHOUT seasonal -- the cleaner must NOT
    // subtract seasonal again. Detection operates directly on residuals.
    // ------------------------------------------------------------------
    std::vector<double> detectionResiduals = deseasResult.residuals;

    if (m_cfg.postOutlier.enabled) {
        LOKI_INFO("Homogenizer: post-outlier removal (method="
                  + m_cfg.postOutlier.method
                  + ", multiplier=" + std::to_string(m_cfg.postOutlier.madMultiplier) + ")");

        auto detector   = buildDetector(m_cfg.postOutlier);
        auto cleanerCfg = buildCleanerConfig(m_cfg.postOutlier);
        loki::outlier::OutlierCleaner cleaner(cleanerCfg, *detector);

        // deseasResult.series = residuals. Pass WITHOUT seasonal --
        // seasonal was already removed in Step 3.
        auto cleanResult = cleaner.clean(deseasResult.series);

        result.postOutlierDetection = cleanResult.detection;

        // Use the cleaned residual values for change point detection.
        detectionResiduals.clear();
        detectionResiduals.reserve(cleanResult.cleaned.size());
        for (std::size_t i = 0; i < cleanResult.cleaned.size(); ++i) {
            detectionResiduals.push_back(cleanResult.cleaned[i].value);
        }

        LOKI_INFO("Homogenizer: post-outlier removed "
                  + std::to_string(cleanResult.detection.nOutliers) + " point(s).");
    }

    result.deseasonalizedValues = detectionResiduals;

    // ------------------------------------------------------------------
    // Step 5 -- Change point detection
    // ------------------------------------------------------------------
    std::vector<double> times;
    times.reserve(working.size());
    for (std::size_t i = 0; i < working.size(); ++i) {
        times.push_back(working[i].time.mjd());
    }

    MultiChangePointDetector detector{m_cfg.detector};
    std::vector<ChangePoint> changePoints = detector.detect(detectionResiduals, times);

    LOKI_INFO("Homogenizer: detected " + std::to_string(changePoints.size()) + " change point(s).");
    for (const auto& cp : changePoints) {
        std::ostringstream oss;
        oss << "  index=" << cp.globalIndex
            << "  mjd="   << cp.mjd
            << "  shift=" << cp.shift
            << "  p="     << cp.pValue;
        LOKI_INFO(oss.str());
    }

    // ------------------------------------------------------------------
    // Step 6 -- Series adjustment
    // ------------------------------------------------------------------
    TimeSeries adjusted = working;

    if (m_cfg.applyAdjustment && !changePoints.empty()) {
        SeriesAdjuster adjuster{m_cfg.adjuster};
        adjusted = adjuster.adjust(working, changePoints);
        LOKI_INFO("Homogenizer: series adjustment applied.");
    } else if (changePoints.empty()) {
        LOKI_INFO("Homogenizer: no change points -- series unchanged.");
    } else {
        LOKI_INFO("Homogenizer: applyAdjustment=false -- series unchanged.");
    }

    result.changePoints   = std::move(changePoints);
    result.adjustedSeries = std::move(adjusted);

    return result;
}