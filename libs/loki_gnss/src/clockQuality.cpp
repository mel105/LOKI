#include <loki/gnss/clockQuality.hpp>

#include <loki/core/exceptions.hpp>
#include <loki/gnss/seriesCheck.hpp>
#include <loki/gnss/signalBands.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>
#include <set>

using namespace loki;

namespace loki::gnss {

namespace {

constexpr double NS = 1.0e9, US = 1.0e6, DAY_S = 86400.0, WEEK_S = 604800.0;
constexpr double SAME_EPOCH_S = 1.0e-3;

GpsTime gpsTime(double seconds)
{
    const double week = std::floor(seconds / WEEK_S);
    return {static_cast<int>(week), seconds - week * WEEK_S};
}

void sortClocks(SatelliteClocks& clocks)
{
    for (auto& [name, series] : clocks) {
        std::stable_sort(series.begin(), series.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
        series.erase(std::unique(series.begin(), series.end(),
                                 [](const auto& a, const auto& b) { return b.first - a.first < SAME_EPOCH_S; }),
                     series.end());
    }
}

GnssSystem systemOf(const std::string& satellite)
{
    for (const GnssSystem s : {GnssSystem::GPS, GnssSystem::GLONASS, GnssSystem::GALILEO, GnssSystem::BEIDOU,
                               GnssSystem::QZSS})
        if (!satellite.empty() && satellite.front() == systemLetter(s)) return s;
    return GnssSystem::UNKNOWN;
}

/// Line by least squares.
struct Line {
    double middle{0.0}, value{0.0}, slope{0.0};
    [[nodiscard]] double at(double t) const { return value + slope * (t - middle); }
};

Line fitLine(const ClockSeries& s, std::size_t from, std::size_t to)
{
    Line         l;
    const double n = static_cast<double>(to - from);
    for (std::size_t i = from; i < to; ++i) l.middle += (s[i].first - s[from].first) / n;
    l.middle += s[from].first;
    for (std::size_t i = from; i < to; ++i) l.value += s[i].second / n;
    double xx = 0.0, xy = 0.0;
    for (std::size_t i = from; i < to; ++i) {
        const double x = s[i].first - l.middle;
        xx += x * x;
        xy += x * (s[i].second - l.value);
    }
    l.slope = xx > 0.0 ? xy / xx : 0.0;
    return l;
}

constexpr std::size_t SIDE = 8;         // epochs of the line on each side of a jump
constexpr std::size_t MIN_SIDE = 3;

/// Difference of the lines after and before the epoch k, both inside the part [from, to).
double jumpAt(const ClockSeries& s, std::size_t k, std::size_t from, std::size_t to)
{
    const double t = 0.5 * (s[k - 1].first + s[k].first);
    return fitLine(s, k, std::min(to, k + SIDE)).at(t) - fitLine(s, k - std::min(SIDE, k - from), k).at(t);
}

/// Sum of squares around a line, without the epoch `skip`.
double scatter(ClockSeries part, std::optional<std::size_t> skip)
{
    if (skip) part.erase(part.begin() + static_cast<std::ptrdiff_t>(*skip));
    const Line l   = fitLine(part, 0, part.size());
    double     sum = 0.0;
    for (const auto& [t, v] : part) sum += (v - l.at(t)) * (v - l.at(t));
    return sum;
}

/// Jumps of a clock [ns] in the part [from, to) without gaps.
void findSteps(ClockSeries& s, std::size_t from, std::size_t to, double limit, std::vector<ClockStep>& out)
{
    constexpr std::size_t MAX_STEPS = 50;
    for (std::size_t found = 0; found < MAX_STEPS; ++found) {
        if (to - from < 2 * MIN_SIDE) return;
        std::size_t best = 0;
        double      size = limit;
        for (std::size_t k = from + MIN_SIDE; k + MIN_SIDE <= to; ++k) {
            const double j = std::abs(jumpAt(s, k, from, to));
            if (j > size) { size = j; best = k; }
        }
        if (best == 0) return;
        // One wrong value looks like two opposite jumps; the better explanation wins.
        const std::size_t a = best - std::min(SIDE, best - from), b = std::min(to, best + SIDE);
        const auto        part = [&](std::size_t i, std::size_t k) {
            return ClockSeries(s.begin() + static_cast<std::ptrdiff_t>(i), s.begin() + static_cast<std::ptrdiff_t>(k));
        };
        const double step = jumpAt(s, best, from, to);
        ClockSeries  levelled = part(a, b);
        for (std::size_t i = best - a; i < levelled.size(); ++i) levelled[i].second -= step;
        const double asStep = scatter(levelled, {});
        std::size_t  wrong  = best;
        double       asOne  = std::numeric_limits<double>::infinity();
        for (std::size_t i = std::max(a, best - 2); i < std::min(b, best + 2); ++i)
            if (const double v = scatter(part(a, b), i - a); v < asOne) { asOne = v; wrong = i; }
        if (asOne < asStep) {
            ClockSeries near = part(a, b);
            near.erase(near.begin() + static_cast<std::ptrdiff_t>(wrong - a));
            const double expected = fitLine(near, 0, near.size()).at(s[wrong].first);
            out.push_back({gpsTime(s[wrong].first), s[wrong].second - expected, true});
            s[wrong].second = expected;
        } else {
            out.push_back({gpsTime(s[best].first), step, false});
            for (std::size_t i = best; i < s.size(); ++i) s[i].second -= step;
        }
    }
}

} // namespace

SatelliteClocks clocksOf(const ClkFile& clk)
{
    SatelliteClocks out;
    for (const ClkRecord& r : clk.records)
        if (r.type == ClkType::AS) out[r.name].emplace_back(r.time.totalSeconds(), r.bias);
    sortClocks(out);
    return out;
}

SatelliteClocks clocksOf(const Sp3File& sp3)
{
    SatelliteClocks out;
    for (const Sp3Epoch& e : sp3.epochs)
        for (const Sp3SatState& s : e.satellites)
            if (!s.clockMissing) out[satelliteName(s.system, s.prn)].emplace_back(e.time.totalSeconds(), s.clk / US);
    sortClocks(out);
    return out;
}

ClockQuality::ClockQuality(double jumpNs, std::vector<std::string> constellations)
    : m_jumpNs(jumpNs), m_constellations(std::move(constellations))
{
    if (jumpNs <= 0.0) throw DataException("ClockQuality: the limit of jumps must be > 0.");
}

ClockQualityResult ClockQuality::analyze(const SatelliteClocks& clocks) const
{
    ClockQualityResult out;

    // -- Times of the file ------------------------------------------------------------
    std::set<double> all;
    for (const auto& [name, series] : clocks)
        for (const auto& [t, v] : series) all.insert(t);
    const std::vector<double> times(all.begin(), all.end());
    if (times.size() < 2) throw DataException("There are less than two epochs of satellite clocks.");
    out.intervalS       = commonInterval(times);
    out.first           = gpsTime(times.front());
    out.last            = gpsTime(times.back());
    out.nEpochs         = times.size();
    const auto position = [&](double t) { return std::llround((t - times.front()) / out.intervalS); };
    const auto count    = static_cast<std::size_t>(position(times.back())) + 1;
    out.nExpectedEpochs = count;
    for (std::size_t i = 1; i < times.size(); ++i)
        if (const auto step = position(times[i]) - position(times[i - 1]); step > 1)
            out.gaps.push_back({gpsTime(times[i - 1]), gpsTime(times[i]), static_cast<std::size_t>(step - 1)});

    SatelliteClocks used;
    for (const auto& [name, series] : clocks) {
        const std::string system = systemConfigName(systemOf(name));
        if (std::find(m_constellations.begin(), m_constellations.end(), system) == m_constellations.end()) continue;
        ClockSeries& s = used[name];
        for (const auto& [t, v] : series) s.emplace_back(t, v * NS);
    }

    // -- Changes common to all clocks ---------------------------------------------------
    {
        constexpr std::size_t            MIN_SATELLITES = 5;
        std::vector<std::vector<double>> changes(count);
        for (const auto& [name, s] : used) {
            std::vector<double> own;
            for (std::size_t i = 1; i < s.size(); ++i)
                if (position(s[i].first) == position(s[i - 1].first) + 1) own.push_back(s[i].second - s[i - 1].second);
            const double usual = medianOf(own);
            for (std::size_t i = 1; i < s.size(); ++i)
                if (position(s[i].first) == position(s[i - 1].first) + 1)
                    changes[static_cast<std::size_t>(position(s[i].first))].push_back(s[i].second - s[i - 1].second - usual);
        }
        std::vector<double> reference(count, 0.0);
        for (std::size_t i = 1; i < count; ++i) {
            const double change = changes[i].size() < MIN_SATELLITES ? 0.0 : medianOf(changes[i]);
            reference[i]        = reference[i - 1] + change;
            if (std::abs(change) > m_jumpNs)
                out.commonSteps.push_back({gpsTime(times.front() + static_cast<double>(i) * out.intervalS), change, false});
        }
        for (auto& [name, s] : used)
            for (auto& [t, v] : s) v -= reference[static_cast<std::size_t>(position(t))];
    }

    // -- Every satellite -------------------------------------------------------------------
    for (auto& [name, s] : used) {
        SatelliteClockQuality q;
        q.satellite = name;
        q.system    = systemOf(name);
        q.nValues   = s.size();
        // Epochs of the file without the satellite.
        const auto place = [&](double t) { return std::lower_bound(times.begin(), times.end(), t) - times.begin(); };
        const auto gap   = [&](double from, double to, std::ptrdiff_t missing) {
            if (missing > 0) q.gaps.push_back({gpsTime(from), gpsTime(to), static_cast<std::size_t>(missing)});
        };
        gap(times.front(), s.front().first, place(s.front().first));
        for (std::size_t i = 1; i < s.size(); ++i)
            gap(s[i - 1].first, s[i].first, place(s[i].first) - place(s[i - 1].first) - 1);
        gap(s.back().first, times.back(), static_cast<std::ptrdiff_t>(times.size()) - 1 - place(s.back().first));

        const Line line  = fitLine(s, 0, s.size());
        q.offsetUs       = clocks.at(name)[s.size() / 2].second * US;
        q.driftNsPerDay  = line.slope * DAY_S;
        double nextPoint = -std::numeric_limits<double>::infinity();
        for (const auto& [t, v] : s) {
            if (t < nextPoint - SAME_EPOCH_S) continue;
            q.curve.emplace_back(t, v - line.at(t));
            nextPoint = t + CURVE_STEP_S;
        }

        // The second difference of white noise has the variance 6 s^2; the median ignores jumps.
        std::vector<double> second;
        for (std::size_t i = 2; i < s.size(); ++i)
            if (position(s[i].first) == position(s[i - 2].first) + 2)
                second.push_back(std::abs(s[i].second - 2.0 * s[i - 1].second + s[i - 2].second));
        constexpr double MEDIAN_TO_SIGMA = 1.4826;
        q.noiseNs                        = MEDIAN_TO_SIGMA * medianOf(second) / std::sqrt(6.0);

        // Clocks wander; only jumps well above the usual differences of both lines count.
        ClockSeries work = s;
        for (std::size_t from = 0, to = 0; from < work.size(); from = to) {
            to = from + 1;
            while (to < work.size() && position(work[to].first) == position(work[to - 1].first) + 1) ++to;
            std::vector<double> usual;
            for (std::size_t k = from + MIN_SIDE; k + MIN_SIDE <= to; ++k) usual.push_back(std::abs(jumpAt(work, k, from, to)));
            if (usual.empty()) continue;
            constexpr double SURE = 8.0;
            findSteps(work, from, to, std::max(m_jumpNs, SURE * MEDIAN_TO_SIGMA * medianOf(usual)), q.steps);
        }
        std::sort(q.steps.begin(), q.steps.end(), [](const ClockStep& a, const ClockStep& b) {
            return a.time.totalSeconds() < b.time.totalSeconds();
        });
        out.satellites.push_back(std::move(q));
    }
    return out;
}

ClockAgreement compareClocks(const SatelliteClocks& a, const SatelliteClocks& b)
{
    // Differences by epoch and constellation.
    std::map<std::pair<long long, char>, std::vector<std::pair<std::string, double>>> epochs;
    for (const auto& [name, left] : a) {
        const auto other = b.find(name);
        if (other == b.end()) continue;
        auto right = other->second.begin();
        for (const auto& [t, v] : left) {
            while (right != other->second.end() && right->first < t - SAME_EPOCH_S) ++right;
            if (right == other->second.end()) break;
            if (right->first < t + SAME_EPOCH_S)
                epochs[{std::llround(t / SAME_EPOCH_S), name.front()}].emplace_back(name, (v - right->second) * NS);
        }
    }
    std::map<std::string, std::pair<double, std::size_t>> sums;
    for (const auto& [key, list] : epochs) {
        std::vector<double> values;
        for (const auto& [name, v] : list) values.push_back(v);
        const double common = medianOf(values);
        for (const auto& [name, v] : list) {
            sums[name].first += (v - common) * (v - common);
            ++sums[name].second;
        }
    }
    ClockAgreement      out;
    std::vector<double> satellites;
    for (const auto& [name, s] : sums) {
        out.nCompared += s.second;
        const double rms = std::sqrt(s.first / static_cast<double>(s.second));
        satellites.push_back(rms);
        if (out.worstSatellite.empty() || rms > out.worstNs) {
            out.worstSatellite = name;
            out.worstNs        = rms;
        }
    }
    if (out.nCompared > 0) out.rmsNs = medianOf(satellites);
    return out;
}

} // namespace loki::gnss
