#pragma once

#include <loki/homogeneity/changePointResult.hpp>
#include <loki/timeseries/timeSeries.hpp>

#include <vector>

namespace loki::homogeneity {

/**
 * @brief Selects which segment stays unchanged during adjustment.
 */
enum class AdjustmentReference {
    FIRST, ///< Oldest (leftmost) segment is the reference.
    LAST   ///< Most recent (rightmost) segment is the reference.
};

/**
 * @brief Configuration for SeriesAdjuster.
 *
 * Defined outside the class to avoid the GCC 13 aggregate-init bug with
 * nested structs that have enum members with default values.
 */
struct SeriesAdjusterConfig {
    /// Reference segment. LAST is the usual climatological convention.
    AdjustmentReference reference{AdjustmentReference::LAST};
};

/**
 * @brief Adjusts a time series by removing mean shifts at detected change points.
 *
 * Given change points sorted by index [cp_0, cp_1, ..., cp_{k-1}] with shifts
 * [s_0, s_1, ..., s_{k-1}] (s = meanAfter - meanBefore), the series has k+1
 * segments. Segment j lies between cp_{j-1} and cp_j.
 *
 * Reference FIRST (segment 0 unchanged):
 *   adjusted[i] = original[i] - (s_0 + ... + s_{j-1})
 *
 * Reference LAST (segment k unchanged):
 *   adjusted[i] = original[i] + (s_j + ... + s_{k-1})
 *
 * The returned TimeSeries has the same timestamps and flags as the input.
 * The metadata componentName receives the suffix "_adj".
 *
 * @note SeriesAdjuster holds only its configuration and is otherwise stateless.
 */
class SeriesAdjuster {
public:

    /// Configuration type alias.
    using Config = SeriesAdjusterConfig;

    /**
     * @brief Constructs the adjuster.
     * @param cfg Adjustment configuration (reference segment).
     */
    explicit SeriesAdjuster(Config cfg = Config{});

    /**
     * @brief Adjusts the time series using the provided change points.
     *
     * Change points are sorted internally by globalIndex, so the order
     * of the input vector does not affect the result.
     *
     * If changePoints is empty, a copy of the original series is returned
     * with the "_adj" suffix appended to the metadata name.
     *
     * @param original     Input time series.
     * @param changePoints Change points produced by MultiChangePointDetector.
     * @return Adjusted TimeSeries with metadata componentName suffix "_adj".
     * @throws AlgorithmException if any globalIndex >= original.size().
     */
    [[nodiscard]]
    loki::TimeSeries adjust(const loki::TimeSeries&         original,
                            const std::vector<ChangePoint>& changePoints) const;

private:

    Config m_cfg;
};

} // namespace loki::homogeneity
