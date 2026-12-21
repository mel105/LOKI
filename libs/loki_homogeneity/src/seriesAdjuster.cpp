#include <loki/homogeneity/seriesAdjuster.hpp>
#include <loki/core/exceptions.hpp>
#include <loki/core/logger.hpp>

#include <algorithm>
#include <string>

using namespace loki;
using namespace loki::homogeneity;

// ---------------------------------------------------------------------------

SeriesAdjuster::SeriesAdjuster(Config cfg)
    : m_cfg{cfg}
{
}

// ---------------------------------------------------------------------------

TimeSeries SeriesAdjuster::adjust(const TimeSeries&               original,
                                  const std::vector<ChangePoint>& changePoints) const
{
    const std::size_t n = original.size();

    // Validate all indices before touching any data.
    for (const auto& cp : changePoints) {
        if (cp.globalIndex >= n) {
            throw AlgorithmException(
                "SeriesAdjuster::adjust: globalIndex " +
                std::to_string(cp.globalIndex) +
                " is out of range (series size = " +
                std::to_string(n) + ").");
        }
    }

    // Sort change points by globalIndex ascending.
    std::vector<ChangePoint> sorted = changePoints;
    std::sort(sorted.begin(), sorted.end(),
              [](const ChangePoint& a, const ChangePoint& b) {
                  return a.globalIndex < b.globalIndex;
              });

    // Build output series with updated metadata.
    SeriesMetadata meta   = original.metadata();
    meta.componentName   += "_adj";

    TimeSeries result;
    result.setMetadata(std::move(meta));
    result.reserve(n);

    const std::size_t numCp = sorted.size();

    const bool refLast = (m_cfg.reference == AdjustmentReference::LAST);

    // correction[j] is subtracted from every value in segment j.
    //   FIRST: correction[j] =  sum of sorted[0..j-1].shift  (correction[0]   = 0)
    //   LAST:  correction[j] = -sum of sorted[j..k-1].shift  (correction[k]   = 0)
    // Both pull every segment toward the mean level of the reference segment.
    std::vector<double> correction(numCp + 1, 0.0);
    if (refLast) {
        for (std::size_t j = numCp; j > 0; --j) {
            correction[j - 1] = correction[j] - sorted[j - 1].shift;
        }
    } else {
        for (std::size_t j = 0; j < numCp; ++j) {
            correction[j + 1] = correction[j] + sorted[j].shift;
        }
    }

    // Forward pass: segmentIdx = number of CPs with globalIndex <= i.
    std::size_t segmentIdx = 0;

    for (std::size_t i = 0; i < n; ++i) {
        while (segmentIdx < numCp && sorted[segmentIdx].globalIndex <= i) {
            ++segmentIdx;
        }

        const double adjustedVal = original[i].value - correction[segmentIdx];
        result.append(original[i].time, adjustedVal, original[i].flag);
    }

    LOKI_INFO("SeriesAdjuster: applied " + std::to_string(numCp) +
              " shift(s) to series '" + original.metadata().componentName +
              "'. Reference = " + (refLast ? "last" : "first") + " segment.");

    return result;
}
