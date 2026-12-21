#include <loki/timeseries/medianYearSeries.hpp>
#include <loki/core/exceptions.hpp>
#include <loki/core/logger.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>
#include <sstream>
#include <vector>

using namespace loki;

namespace loki {

// =============================================================================
//  Constants
// =============================================================================

namespace {

// Profile follows the non-leap calendar; Feb 29 shares the Feb 28 slot so
// that every calendar date maps to the same slot in all years.
constexpr int    DAYS_PER_PROFILE    = 365;
constexpr int    FEB_28_DOY          = 59;
constexpr double SLOT_TOLERANCE_DAYS = 1.0e-8;

} // anonymous namespace

// =============================================================================
//  Construction
// =============================================================================

MedianYearSeries::MedianYearSeries(const TimeSeries& series, Config cfg)
    : m_cfg(cfg)
{
    if (!series.isSorted()) {
        throw AlgorithmException(
            "MedianYearSeries: series is not sorted. Call sortByTime() first.");
    }
    if (series.size() < 2) {
        throw DataException(
            "MedianYearSeries: series must have at least 2 observations.");
    }

    m_stepDays = estimateStep(series);

    if (m_stepDays < m_cfg.maxResolutionDays - SLOT_TOLERANCE_DAYS) {
        std::ostringstream oss;
        oss << "MedianYearSeries: estimated sampling step ("
            << m_stepDays << " days) is finer than maxResolutionDays ("
            << m_cfg.maxResolutionDays
            << "). Use LINEAR or FORWARD_FILL for sub-hourly data.";
        throw ConfigException(oss.str());
    }

    const int raw     = static_cast<int>(std::round(1.0 / m_stepDays));
    m_slotsPerDay     = std::max(1, std::min(raw, 24));

    const double spanYears =
        (series[series.size() - 1].time.mjd() - series[0].time.mjd()) / 365.25;
    if (static_cast<int>(spanYears) < m_cfg.minYears) {
        std::ostringstream oss;
        oss << "MedianYearSeries: series spans only "
            << spanYears << " years (minYears=" << m_cfg.minYears
            << "). Profile will be computed from available data.";
        LOKI_WARNING(oss.str());
    }

    computeProfile(series);
}

// =============================================================================
//  Query interface
// =============================================================================

double MedianYearSeries::valueAt(const TimeStamp& ts) const noexcept
{
    return m_profile[slotIndex(ts)];
}

std::size_t MedianYearSeries::profileSize() const noexcept
{
    return m_profile.size();
}

double MedianYearSeries::stepDays() const noexcept
{
    return m_stepDays;
}

int MedianYearSeries::slotsPerDay() const noexcept
{
    return m_slotsPerDay;
}

// =============================================================================
//  Private helpers
// =============================================================================

double MedianYearSeries::estimateStep(const TimeSeries& series)
{
    std::vector<double> diffs;
    diffs.reserve(series.size() - 1);
    for (std::size_t i = 1; i < series.size(); ++i) {
        const double d = series[i].time.mjd() - series[i - 1].time.mjd();
        if (d > 0.0) diffs.push_back(d);
    }
    if (diffs.empty()) {
        throw ConfigException(
            "MedianYearSeries: all consecutive timestamps are identical -- "
            "cannot determine sampling resolution.");
    }

    const std::size_t mid = diffs.size() / 2;
    std::nth_element(diffs.begin(),
                     diffs.begin() + static_cast<std::ptrdiff_t>(mid),
                     diffs.end());
    double median = diffs[mid];
    if (diffs.size() % 2 == 0 && mid > 0) {
        const auto it = std::max_element(
            diffs.begin(),
            diffs.begin() + static_cast<std::ptrdiff_t>(mid));
        median = (median + *it) / 2.0;
    }
    return median;
}

// -----------------------------------------------------------------------------

void MedianYearSeries::computeProfile(const TimeSeries& series)
{
    const std::size_t totalSlots =
        static_cast<std::size_t>(DAYS_PER_PROFILE) *
        static_cast<std::size_t>(m_slotsPerDay);

    std::vector<std::vector<double>> buckets(totalSlots);

    std::size_t skippedNaN = 0;
    for (std::size_t i = 0; i < series.size(); ++i) {
        if (!isValid(series[i])) {
            ++skippedNaN;
            continue;
        }
        const std::size_t slot = slotIndex(series[i].time);
        buckets[slot].push_back(series[i].value);
    }

    if (skippedNaN > 0) {
        LOKI_INFO("MedianYearSeries: skipped " + std::to_string(skippedNaN) +
                  " NaN observation(s) during profile computation.");
    }

    m_profile.resize(totalSlots);
    std::size_t thinSlots = 0;

    std::vector<bool> valid(totalSlots, false);

    for (std::size_t s = 0; s < totalSlots; ++s) {
        auto& bucket = buckets[s];
        if (static_cast<int>(bucket.size()) < m_cfg.minYears) {
            m_profile[s] = std::numeric_limits<double>::quiet_NaN();
            ++thinSlots;
            continue;
        }
        valid[s] = true;
        const std::size_t mid = bucket.size() / 2;
        std::nth_element(bucket.begin(),
                         bucket.begin() + static_cast<std::ptrdiff_t>(mid),
                         bucket.end());
        double med = bucket[mid];
        if (bucket.size() % 2 == 0 && mid > 0) {
            const auto it = std::max_element(
                bucket.begin(),
                bucket.begin() + static_cast<std::ptrdiff_t>(mid));
            med = (med + *it) / 2.0;
        }
        m_profile[s] = med;
    }

    if (thinSlots > 0) {
        const bool filled = fillThinSlots(valid);
        std::ostringstream oss;
        oss << "MedianYearSeries: " << thinSlots << " slot(s) out of "
            << totalSlots << " have fewer than " << m_cfg.minYears
            << " valid value(s) and "
            << (filled ? "were interpolated from neighbouring slots."
                       : "will return NaN (no valid slot to interpolate from).");
        LOKI_WARNING(oss.str());
    }

    LOKI_INFO("MedianYearSeries: profile computed. slots=" +
              std::to_string(totalSlots) +
              ", slotsPerDay=" + std::to_string(m_slotsPerDay) +
              ", stepDays=" + std::to_string(m_stepDays) + ".");
}

// -----------------------------------------------------------------------------

bool MedianYearSeries::fillThinSlots(const std::vector<bool>& valid)
{
    const std::size_t total = m_profile.size();

    std::vector<std::size_t> validIdx;
    for (std::size_t s = 0; s < total; ++s) {
        if (valid[s]) validIdx.push_back(s);
    }
    if (validIdx.empty()) {
        return false;
    }

    // Walk each gap between consecutive valid slots (circularly, so the gap
    // across the year boundary is bridged too) and interpolate linearly.
    for (std::size_t k = 0; k < validIdx.size(); ++k) {
        const std::size_t a = validIdx[k];
        const std::size_t b = validIdx[(k + 1) % validIdx.size()];
        const std::size_t gap = (b + total - a) % total;  // 0 when only one valid slot
        const std::size_t span = (gap == 0) ? total : gap;
        const double va = m_profile[a];
        const double vb = m_profile[b];
        for (std::size_t j = 1; j < span; ++j) {
            const double w = static_cast<double>(j) / static_cast<double>(span);
            m_profile[(a + j) % total] = va + w * (vb - va);
        }
    }
    return true;
}

// -----------------------------------------------------------------------------

std::size_t MedianYearSeries::slotIndex(const TimeStamp& ts) const noexcept
{
    const int month = ts.month();
    const int day   = ts.day();

    static constexpr int MONTH_START[13] = {
        0, 0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334
    };

    // Non-leap day-of-year; Feb 29 is merged into Feb 28.
    const int doy = (month == 2 && day == 29) ? FEB_28_DOY
                                              : MONTH_START[month] + day;

    const double fracDay  = ts.mjd() - std::floor(ts.mjd());
    const int    slotOfDay =
        static_cast<int>(fracDay * m_slotsPerDay + 0.5) % m_slotsPerDay;

    const int safeDoy = std::max(1, std::min(doy, DAYS_PER_PROFILE));

    return static_cast<std::size_t>((safeDoy - 1) * m_slotsPerDay + slotOfDay);
}

} // namespace loki
