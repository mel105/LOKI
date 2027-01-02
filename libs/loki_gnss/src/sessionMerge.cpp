#include <loki/gnss/sessionMerge.hpp>
#include <loki/core/exceptions.hpp>
#include <loki/core/logger.hpp>

#include <algorithm>
#include <cmath>
#include <iterator>
#include <limits>
#include <string>
#include <utility>

using namespace loki;

namespace loki::gnss {

namespace {

// Epochs closer than this are the same epoch [s].
constexpr double SAME_EPOCH_S = 1.0e-3;

template <typename T>
void appendAll(std::vector<T>& dst, const std::vector<T>& src)
{
    dst.insert(dst.end(), src.begin(), src.end());
}

} // namespace

ObsFile mergeObsFiles(std::vector<ObsFile> parts)
{
    std::erase_if(parts, [](const ObsFile& p) { return p.epochs.empty(); });
    if (parts.empty())
        throw DataException("GNSS: the OBS input contains no epochs.");

    std::stable_sort(parts.begin(), parts.end(), [](const ObsFile& a, const ObsFile& b) {
        return a.epochs.front().time.totalSeconds() < b.epochs.front().time.totalSeconds();
    });

    ObsFile     out     = std::move(parts.front());
    std::size_t dropped = 0;
    for (std::size_t i = 1; i < parts.size(); ++i) {
        ObsFile& p = parts[i];
        const auto& a = out.receiver;
        const auto& b = p.receiver;
        if (a.antennaType != b.antennaType || a.antDeltaH != b.antDeltaH
            || a.antDeltaE != b.antDeltaE || a.antDeltaN != b.antDeltaN)
            LOKI_WARNING("GNSS: OBS files have different antenna headers; the header "
                         "of the earliest file is used.");
        // Mixed sampling: 0 lets the solver derive the interval from the data.
        if (std::abs(out.interval - p.interval) > SAME_EPOCH_S) out.interval = 0.0;

        double last = out.epochs.back().time.totalSeconds();
        for (auto& ep : p.epochs) {
            const double t = ep.time.totalSeconds();
            if (t <= last + SAME_EPOCH_S) { ++dropped; continue; }
            last = t;
            out.epochs.push_back(std::move(ep));
        }
    }
    if (dropped > 0)
        LOKI_WARNING("GNSS: " + std::to_string(dropped)
                     + " epochs from overlapping OBS files were dropped.");
    return out;
}

std::vector<ProductDate> observedDays(const ObsFile& obs)
{
    std::vector<ProductDate> days;
    long long lastDay = std::numeric_limits<long long>::min();
    for (const auto& ep : obs.epochs) {
        const auto day = ProductDate::gpsDayNumber(ep.time.week, ep.time.sow);
        if (day == lastDay) continue;
        lastDay = day;
        days.push_back(ProductDate::fromGpsDayNumber(day));
    }
    return days;
}

void appendNav(NavFile& dst, const NavFile& src)
{
    appendAll(dst.gpsEph,  src.gpsEph);
    appendAll(dst.qzsEph,  src.qzsEph);
    appendAll(dst.galEph,  src.galEph);
    appendAll(dst.gloEph,  src.gloEph);
    appendAll(dst.bdsEph,  src.bdsEph);
    appendAll(dst.sbasEph, src.sbasEph);
}

void appendSp3(Sp3File& dst, const Sp3File& src)
{
    const double last = dst.epochs.empty() ? -std::numeric_limits<double>::infinity()
                                           : dst.epochs.back().time.totalSeconds();
    std::copy_if(src.epochs.begin(), src.epochs.end(), std::back_inserter(dst.epochs),
                 [last](const Sp3Epoch& e) {
                     return e.time.totalSeconds() > last + SAME_EPOCH_S;
                 });
}

void appendClk(ClkFile& dst, const ClkFile& src)
{
    double last = -std::numeric_limits<double>::infinity();
    for (const auto& r : dst.records) last = std::max(last, r.time.totalSeconds());
    std::copy_if(src.records.begin(), src.records.end(), std::back_inserter(dst.records),
                 [last](const ClkRecord& r) {
                     return r.time.totalSeconds() > last + SAME_EPOCH_S;
                 });
}

} // namespace loki::gnss
