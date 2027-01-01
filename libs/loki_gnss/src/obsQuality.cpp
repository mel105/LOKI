#include <loki/gnss/obsQuality.hpp>

#include <loki/core/exceptions.hpp>
#include <loki/geodesy/coordTransform.hpp>
#include <loki/gnss/gnssUtils.hpp>
#include <loki/gnss/keplerOrbit.hpp>
#include <loki/gnss/relativity.hpp>
#include <loki/gnss/signalBands.hpp>
#include <loki/math/ellipsoid.hpp>

#include <Eigen/Dense>

#include <algorithm>
#include <cmath>
#include <deque>
#include <numbers>
#include <optional>
#include <set>
#include <utility>

using namespace loki;

namespace loki::gnss {

namespace {

constexpr double LIGHT            = 299792458.0;    // [m/s]
constexpr double TO_RAD           = std::numbers::pi / 180.0;
constexpr double NONE             = std::numeric_limits<double>::quiet_NaN();
constexpr double ORBIT_STEP_S     = 60.0;           // positions between are interpolated, error 250 m
constexpr double SAME_EPOCH_S     = 1.0e-3;
constexpr double GAP_FACTOR       = 1.5;            // steps longer than this many intervals are gaps
constexpr double CLOCK_JUMP_S     = 1.0e-4;         // receivers move the clock by whole milliseconds
constexpr double MAX_BRIDGE_S     = 600.0;          // combinations are not compared over longer gaps
constexpr double PASS_GAP_S       = 1800.0;         // without elevations: a later return is a new pass
constexpr double IONO_RATE_FIRST  = 0.002;          // [m/s], unknown change of the first step of an arc
constexpr double IONO_RATE_CHANGE = 0.0003;         // [m/s], change of the known rate
constexpr double FULL_ELEVATION   = 30.0;           // [deg], the noise of phases grows under it
constexpr double LOWEST_ELEVATION = 5.0;            // [deg], it does not grow under this one
constexpr double UNKNOWN_NOISE    = 2.0;            // noise factor without elevations
constexpr std::size_t RATE_MEMORY = 5;              // steps used for the rate of the ionosphere
constexpr std::size_t RATE_KNOWN  = 3;              // fewer steps do not give a reliable rate
constexpr double WIDE_LANE_SPAN_S = 300.0;          // length of the means before and after a jump
constexpr std::size_t WIDE_LANE_MIN = 5, WIDE_LANE_POINTS = 10;
constexpr double WIDE_LANE_SIGMAS = 3.0;
constexpr double WIDE_LANE_ALONE  = 2.0;            // limits; smaller jumps need a trace in the phases too
constexpr double PHASE_TRACE      = 0.25;           // of the geometry-free limit
constexpr std::size_t POSITION_EPOCHS = 25;         // epochs used for the position
constexpr double MOVING_M         = 100.0;          // spread of positions of a moving antenna
constexpr double ZENITH_TROPO_M   = 2.4;
constexpr std::size_t MIN_SATELLITES = 5;
constexpr std::size_t MIN_ARC_POINTS = 10;

using SatKey = std::pair<GnssSystem, int>;

double median(std::vector<double> v)
{
    if (v.empty()) return NONE;
    const auto mid = v.begin() + static_cast<std::ptrdiff_t>(v.size() / 2);
    std::nth_element(v.begin(), mid, v.end());
    return *mid;
}

// -- Directions to satellites ------------------------------------------------

struct Direction {
    double elevation{NONE};     // [deg]
    double azimuth  {NONE};     // [deg]
    bool   valid    {false};
};

/// Elevation and azimuth of satellites from broadcast orbits, tabulated by minutes.
class Sky {
public:
    Sky(const NavFile& nav, const std::array<double, 3>& station)
        : m_nav(nav), m_station(station[0], station[1], station[2])
    {
        const auto geod = geodesy::ecef2geod({station[0], station[1], station[2]},
                                             math::makeEllipsoid(math::EllipsoidModel::WGS84));
        m_rotation = geodesy::ecefEnuRotMat(geod.lat, geod.lon);
    }

    Direction look(const SatKey& sat, const GpsTime& t)
    {
        const double    node = t.totalSeconds() / ORBIT_STEP_S;
        const long long k    = static_cast<long long>(std::floor(node));
        const double    f    = node - static_cast<double>(k);
        const SatState  a    = _state(sat, k);
        if (!a.valid) return {};
        const SatState b = f > 0.0 ? _state(sat, k + 1) : a;
        if (!b.valid) return {};
        const Eigen::Vector3d p(a.x + f * (b.x - a.x), a.y + f * (b.y - a.y), a.z + f * (b.z - a.z));
        const Eigen::Vector3d enu = m_rotation * (p - m_station);
        Direction             d;
        d.elevation = std::atan2(enu.z(), std::hypot(enu.x(), enu.y())) / TO_RAD;
        d.azimuth   = std::atan2(enu.x(), enu.y()) / TO_RAD;
        if (d.azimuth < 0.0) d.azimuth += 360.0;
        d.valid = true;
        return d;
    }

private:
    SatState _state(const SatKey& sat, long long k)
    {
        auto& table = m_table[sat];
        const auto it = table.find(k);
        if (it != table.end()) return it->second;
        const GpsTime t = shiftTime(GpsTime{}, static_cast<double>(k) * ORBIT_STEP_S);
        return table[k] = KeplerOrbit::compute(m_nav, sat.first, sat.second, t);
    }

    const NavFile&                                m_nav;
    Eigen::Vector3d                               m_station;
    Eigen::Matrix3d                               m_rotation;
    std::map<SatKey, std::map<long long, SatState>> m_table;
};

/// Satellites of the constellation that have an ephemeris.
std::set<int> satellitesInNav(const NavFile& nav, GnssSystem system)
{
    std::set<int> out;
    const auto    take = [&out](const auto& list) { for (const auto& e : list) out.insert(e.prn); };
    if (system == GnssSystem::GPS)     take(nav.gpsEph);
    if (system == GnssSystem::QZSS)    take(nav.qzsEph);
    if (system == GnssSystem::GALILEO) take(nav.galEph);
    if (system == GnssSystem::GLONASS) take(nav.gloEph);
    if (system == GnssSystem::BEIDOU)  take(nav.bdsEph);
    return out;
}

// -- Position and clock of the receiver --------------------------------------

struct CodeRange {
    Eigen::Vector3d satellite;  // at the time of transmission, turned by the travel time
    double          range{0.0}; // pseudorange without the clock of the satellite [m]
};

std::vector<CodeRange> codeRanges(const ObsEpoch& ep, const NavFile& nav, GnssSystem system)
{
    std::vector<CodeRange> out;
    for (const auto& s : ep.satellites) {
        if (s.system != system) continue;
        const double p = selectPseudorange(s, s.system);
        if (p == 0.0) continue;
        const SatState st = KeplerOrbit::compute(nav, s.system, s.prn, shiftTime(ep.time, -p / LIGHT));
        if (!st.valid) continue;
        // The clock of the receiver is in p / c; 1 ms of it turns the satellite by 2 m only.
        const auto r = Relativity::rotateSatPosition({st.x, st.y, st.z}, p / LIGHT);
        out.push_back({Eigen::Vector3d(r[0], r[1], r[2]), p + st.clkBias * LIGHT});
    }
    return out;
}

struct CodeSolution {
    Eigen::Vector3d position;
    double          clockS{0.0};
};

/// Position and clock of one epoch by least squares, without corrections for the ionosphere.
std::optional<CodeSolution> solveEpoch(const std::vector<CodeRange>& data)
{
    constexpr double EARTH_RADIUS = 6371000.0, CONVERGED_M = 0.1, MAX_RMS_M = 100.0;
    constexpr int    MAX_ITERATIONS = 15;
    if (data.size() < MIN_SATELLITES) return std::nullopt;
    Eigen::Vector3d sum = Eigen::Vector3d::Zero();
    for (const auto& d : data) sum += d.satellite;
    Eigen::Vector3d x     = sum.normalized() * EARTH_RADIUS;    // under the satellites
    double          clock = 0.0;
    for (int it = 0; it < MAX_ITERATIONS; ++it) {
        Eigen::MatrixXd h(static_cast<Eigen::Index>(data.size()), 4);
        Eigen::VectorXd l(static_cast<Eigen::Index>(data.size()));
        for (std::size_t i = 0; i < data.size(); ++i) {
            const auto            row = static_cast<Eigen::Index>(i);
            const Eigen::Vector3d d   = data[i].satellite - x;
            const double          rho = d.norm();
            const double          sinE = std::max(d.dot(x.normalized()) / rho, std::sin(LOWEST_ELEVATION * TO_RAD));
            h.row(row) << -d.transpose() / rho, 1.0;
            l(row) = data[i].range - rho - clock - ZENITH_TROPO_M / sinE;
            h.row(row) *= sinE;         // weight: low satellites are noisy
            l(row) *= sinE;
        }
        const Eigen::Vector4d dx = h.colPivHouseholderQr().solve(l);
        if (!dx.allFinite()) return std::nullopt;
        x += dx.head<3>();
        clock += dx(3);
        if (dx.head<3>().norm() < CONVERGED_M) {
            const double rms = (l - h * dx).norm() / std::sqrt(static_cast<double>(data.size()));
            if (rms > MAX_RMS_M) return std::nullopt;
            return CodeSolution{x, clock / LIGHT};
        }
    }
    return std::nullopt;
}

// -- Signals of one satellite ------------------------------------------------

const ObsValue* find(const SatObs& s, const std::string& code)
{
    const auto it = s.obs.find(code);
    return it != s.obs.end() && it->second.valid && it->second.value != 0.0 ? &it->second : nullptr;
}

/// One record of a satellite.
struct Record {
    std::size_t   epoch{0};         // index to the sorted epochs
    double        time{0.0};        // [s]
    const SatObs* obs{nullptr};
    Direction     direction;
    bool          breakBefore{false};
};

/// Best phase and the code measured with it on one band.
struct BandChoice {
    std::string phase, code;
    double      frequency{0.0};
    std::size_t count{0};
};

/// Bands of a satellite, the most complete one first.
std::vector<BandChoice> chooseBands(const std::vector<Record>& records, GnssSystem system, int channel)
{
    std::map<std::string, std::size_t> counts;
    for (const auto& r : records)
        for (const auto& [code, value] : r.obs->obs)
            if (value.valid && value.value != 0.0 && code.size() == 3) ++counts[code];

    std::map<char, BandChoice> bands;
    for (const auto& [code, n] : counts) {
        const double f = bandFrequency(system, code[1], channel);
        if (code[0] != 'L' || f == 0.0) continue;
        BandChoice& b = bands[code[1]];
        if (n > b.count) b = {code, {}, f, n};
    }
    std::vector<BandChoice> out;
    for (auto& [band, b] : bands) {
        b.code = "C" + b.phase.substr(1);
        if (counts.count(b.code) == 0) {
            std::size_t best = 0;
            b.code.clear();
            for (const auto& [code, n] : counts)
                if (code[0] == 'C' && code[1] == band && n > best) { best = n; b.code = code; }
        }
        out.push_back(b);
    }
    std::stable_sort(out.begin(), out.end(),
                     [](const BandChoice& a, const BandChoice& b) { return a.count > b.count; });
    return out;
}

/// Phase in metres, NaN when missing.
double phaseMetres(const Record& r, const BandChoice& band)
{
    const ObsValue* v = find(*r.obs, band.phase);
    return v ? v->value * LIGHT / band.frequency : NONE;
}

double phaseNoiseFactor(const Direction& d)
{
    if (!d.valid) return UNKNOWN_NOISE;
    const double e = std::clamp(d.elevation, LOWEST_ELEVATION, FULL_ELEVATION);
    return std::sin(FULL_ELEVATION * TO_RAD) / std::sin(e * TO_RAD);
}

/// Jumps of the difference of two phases against its steady change; marks the records.
/// Returns the jump of each record as a multiple of the limit without the ionosphere.
std::vector<double> findGeometryFreeSlips(const std::vector<Record>& records, const BandChoice& a, const BandChoice& b,
                           double limitM, std::vector<bool>& slip)
{
    std::vector<double> size(records.size(), 0.0);
    std::deque<double>  rates;
    double              last = NONE, lastTime = 0.0;
    bool                jumped = false;
    for (std::size_t i = 0; i < records.size(); ++i) {
        const double value = phaseMetres(records[i], a) - phaseMetres(records[i], b);
        if (records[i].breakBefore) { last = NONE; rates.clear(); }
        if (!std::isfinite(value)) continue;
        const double dt = records[i].time - lastTime;
        if (std::isfinite(last) && dt <= MAX_BRIDGE_S) {
            const double rate    = rates.empty() ? 0.0 : median({rates.begin(), rates.end()});
            const double unknown = (rates.size() < RATE_KNOWN ? IONO_RATE_FIRST : IONO_RATE_CHANGE) * dt;
            const double jump    = value - last - rate * dt;
            const double limit   = limitM * phaseNoiseFactor(records[i].direction);
            size[i]              = std::abs(jump) / limit;
            if (std::abs(jump) > limit + unknown) {
                slip[i] = true;
                // Two jumps in a row: the rate can be wrong, find it again.
                if (jumped) rates.clear();
                jumped = true;
            } else {
                jumped = false;
                rates.push_back((value - last) / dt);
                if (rates.size() > RATE_MEMORY) rates.pop_front();
            }
        } else {
            rates.clear();
        }
        last     = value;
        lastTime = records[i].time;
    }
    return size;
}

/// Jumps of the wide-lane ambiguity: means before and after each record are compared.
/// Multipath of the codes looks like a small jump, therefore the phases have to show one as well.
void findWideLaneSlips(const std::vector<Record>& records, const BandChoice& a, const BandChoice& b,
                       double limitCycles, double intervalS, const std::vector<double>& phaseJump,
                       std::vector<bool>& slip)
{
    if (a.code.empty() || b.code.empty()) return;
    const auto window = std::max(WIDE_LANE_POINTS,
                                 static_cast<std::size_t>(std::ceil(WIDE_LANE_SPAN_S / intervalS)));
    std::vector<std::size_t> index;         // records of the current segment
    std::vector<double>      value;
    const auto               close = [&]() {
        const std::size_t   n = value.size();
        std::vector<double> sum(n + 1, 0.0), sum2(n + 1, 0.0);
        const double        origin = n > 0 ? value.front() : 0.0;
        for (std::size_t i = 0; i < n; ++i) {
            const double v = value[i] - origin;
            sum[i + 1]     = sum[i] + v;
            sum2[i + 1]    = sum2[i] + v * v;
        }
        const auto part = [&](std::size_t from, std::size_t to) {
            const double count = static_cast<double>(to - from);
            const double mean  = (sum[to] - sum[from]) / count;
            return std::pair(mean, std::max(0.0, (sum2[to] - sum2[from]) / count - mean * mean));
        };
        std::vector<double> jump(n, 0.0);
        for (std::size_t i = WIDE_LANE_MIN; i + WIDE_LANE_MIN <= n; ++i) {
            const auto [m1, v1] = part(i - std::min(i, window), i);
            const auto [m2, v2] = part(i, std::min(n, i + window));
            const double d = std::abs(m2 - m1);
            if (d > std::max(limitCycles, WIDE_LANE_SIGMAS * std::sqrt(0.5 * (v1 + v2)))) jump[i] = d;
        }
        // Only the largest jump of a neighbourhood is the slip.
        for (std::size_t i = 0; i < n; ++i) {
            if (jump[i] == 0.0) continue;
            const auto from = jump.begin() + static_cast<std::ptrdiff_t>(i - std::min(i, window));
            const auto to   = jump.begin() + static_cast<std::ptrdiff_t>(std::min(n, i + window + 1));
            if (std::max_element(from, to) != jump.begin() + static_cast<std::ptrdiff_t>(i)) continue;
            // The noise of the codes can move the largest jump by a record.
            std::size_t best = i;
            for (const std::size_t k : {i - 1, i + 1})
                if (k < n && phaseJump[index[k]] > phaseJump[index[best]]) best = k;
            if (jump[i] > WIDE_LANE_ALONE * limitCycles || phaseJump[index[best]] > PHASE_TRACE)
                slip[index[best]] = true;
        }
        index.clear();
        value.clear();
    };
    const double lane = LIGHT / (a.frequency - b.frequency);
    for (std::size_t i = 0; i < records.size(); ++i) {
        const Record& r = records[i];
        if (r.breakBefore || slip[i]
            || (!index.empty() && r.time - records[index.back()].time > MAX_BRIDGE_S)) close();
        const ObsValue* pa = find(*r.obs, a.code);
        const ObsValue* pb = find(*r.obs, b.code);
        const double    la = phaseMetres(r, a), lb = phaseMetres(r, b);
        if (!pa || !pb || !std::isfinite(la) || !std::isfinite(lb)) continue;
        const double phase = (a.frequency * la - b.frequency * lb) / (a.frequency - b.frequency);
        const double code  = (a.frequency * pa->value + b.frequency * pb->value) / (a.frequency + b.frequency);
        index.push_back(i);
        value.push_back((phase - code) / lane);
    }
    close();
}

} // namespace

// =============================================================================
//  Result types
// =============================================================================

std::string interruptionName(InterruptionKind kind)
{
    switch (kind) {
        case InterruptionKind::GAP:      return "gap";
        case InterruptionKind::REPORTED: return "reported";
        default:                         return "slip";
    }
}

double SignalCell::multipath() const
{
    return nMultipath == 0 ? NONE : std::sqrt(sumMultipath2 / static_cast<double>(nMultipath));
}

double SignalCell::strength() const
{
    return nStrength == 0 ? NONE : sumStrength / static_cast<double>(nStrength);
}

void SignalCell::add(const SignalCell& other)
{
    nMultipath += other.nMultipath;
    sumMultipath2 += other.sumMultipath2;
    nStrength += other.nStrength;
    sumStrength += other.sumStrength;
}

SignalCell SignalQuality::ring(int elevationBin) const
{
    SignalCell out;
    for (int a = 0; a < AZIMUTH_BINS; ++a)
        out.add(sky[static_cast<std::size_t>(elevationBin * AZIMUTH_BINS + a)]);
    return out;
}

// =============================================================================
//  ObsQuality
// =============================================================================

ObsQuality::ObsQuality(GnssQcConfig cfg, std::vector<std::string> systems, double elevMaskDeg)
    : m_cfg(cfg), m_systems(std::move(systems)), m_elevMaskDeg(elevMaskDeg)
{}

ObsQualityResult ObsQuality::analyze(const ObsFile& obs, const NavFile* nav) const
{
    ObsQualityResult out;
    const auto       enabled = [this](GnssSystem s) {
        return std::find(m_systems.begin(), m_systems.end(), systemConfigName(s)) != m_systems.end();
    };

    // -- Epochs in time order, each one once -----------------------------------
    std::vector<const ObsEpoch*> epochs;
    double                       newest = -std::numeric_limits<double>::infinity();
    for (const auto& ep : obs.epochs) {
        if (ep.satellites.empty()) continue;            // nothing was measured
        const double t = ep.time.totalSeconds();
        if (t < newest + SAME_EPOCH_S) ++out.nDisorderedEpochs;
        newest = std::max(newest, t);
        epochs.push_back(&ep);
    }
    const auto seconds = [&epochs](std::size_t i) { return epochs[i]->time.totalSeconds(); };
    std::stable_sort(epochs.begin(), epochs.end(), [](const ObsEpoch* a, const ObsEpoch* b) {
        return a->time.totalSeconds() < b->time.totalSeconds();
    });
    epochs.erase(std::unique(epochs.begin(), epochs.end(), [](const ObsEpoch* a, const ObsEpoch* b) {
        return b->time.totalSeconds() - a->time.totalSeconds() < SAME_EPOCH_S;
    }), epochs.end());
    if (epochs.size() < 2) throw DataException("ObsQuality: the OBS file has fewer than two epochs.");

    std::vector<double> steps;
    for (std::size_t i = 1; i < epochs.size(); ++i) steps.push_back(seconds(i) - seconds(i - 1));
    out.intervalS       = std::round(median(steps) / SAME_EPOCH_S) * SAME_EPOCH_S;
    out.nEpochs         = epochs.size();
    out.nExpectedEpochs = static_cast<std::size_t>(
        std::llround((seconds(epochs.size() - 1) - seconds(0)) / out.intervalS)) + 1;
    for (std::size_t i = 1; i < epochs.size(); ++i) {
        const double step = seconds(i) - seconds(i - 1);
        if (step > GAP_FACTOR * out.intervalS)
            out.gaps.push_back({epochs[i - 1]->time, epochs[i]->time,
                                static_cast<std::size_t>(std::llround(step / out.intervalS)) - 1});
    }

    // -- Satellites ------------------------------------------------------------
    std::map<SatKey, std::vector<Record>> satellites;
    out.epochs.resize(epochs.size());
    for (std::size_t i = 0; i < epochs.size(); ++i) {
        out.epochs[i].time = epochs[i]->time;
        for (const auto& s : epochs[i]->satellites) {
            if (!enabled(s.system) || s.obs.empty()) continue;
            auto& list = satellites[{s.system, s.prn}];
            if (!list.empty() && list.back().epoch == i) continue;      // written twice
            list.push_back({i, seconds(i), &s, {}, false});
            ++out.epochs[i].satellites[s.system];
        }
    }

    // -- Position and clock ----------------------------------------------------
    bool            moving = false;
    Eigen::Vector3d station(obs.receiver.approxX, obs.receiver.approxY, obs.receiver.approxZ);
    const bool      inHeader = station.norm() > 1.0e6;
    GnssSystem      clockSystem = GnssSystem::UNKNOWN;
    if (nav != nullptr) {
        std::map<GnssSystem, std::size_t> counts;
        for (const auto& [sat, records] : satellites)
            if (!satellitesInNav(*nav, sat.first).empty()) counts[sat.first] += records.size();
        // GPS unless it is missing: its orbits and clocks are the safest choice.
        for (const auto& [system, n] : counts)
            if (clockSystem == GnssSystem::UNKNOWN || n > 2 * counts[clockSystem]) clockSystem = system;

        std::array<std::vector<double>, 3> xyz;
        const std::size_t                  step = std::max<std::size_t>(1, epochs.size() / POSITION_EPOCHS);
        for (std::size_t i = 0; i < epochs.size(); i += step) {
            const auto s = solveEpoch(codeRanges(*epochs[i], *nav, clockSystem));
            if (s) for (std::size_t k = 0; k < 3; ++k) xyz[k].push_back(s->position[static_cast<Eigen::Index>(k)]);
        }
        if (xyz[0].size() >= 3) {
            for (std::size_t k = 0; k < 3; ++k) {
                out.position[k] = median(xyz[k]);
                std::vector<double> off;
                for (const double v : xyz[k]) off.push_back(std::abs(v - out.position[k]));
                moving = moving || median(off) > MOVING_M;
            }
            const Eigen::Vector3d computed(out.position[0], out.position[1], out.position[2]);
            out.hasPosition = true;
            if (inHeader && !moving) out.headerDistanceM = (computed - station).norm();
            station = computed;
        }
    }
    out.hasElevations = nav != nullptr && (out.hasPosition || inHeader);
    if (out.hasPosition) {
        for (std::size_t i = 0; i < epochs.size(); ++i) {
            const auto data = codeRanges(*epochs[i], *nav, clockSystem);
            if (moving) {
                if (const auto s = solveEpoch(data)) out.epochs[i].clockS = s->clockS;
                continue;
            }
            std::vector<double> clocks;
            for (const auto& d : data) clocks.push_back((d.range - (d.satellite - station).norm()) / LIGHT);
            out.epochs[i].clockS = median(clocks);
        }
    }

    // Code against phase: a jump common to the satellites is a jump of the clock in the code only.
    std::vector<double> codeJump(epochs.size(), 0.0);
    {
        std::vector<std::vector<double>> steps2(epochs.size());
        std::map<int, int>               channels;
        if (nav != nullptr) for (const auto& e : nav->gloEph) channels[e.prn] = e.freqCh;
        for (const auto& [sat, records] : satellites) {
            if (sat.first == GnssSystem::GLONASS && channels.count(sat.second) == 0) continue;
            const auto bands = chooseBands(records, sat.first,
                                           sat.first == GnssSystem::GLONASS ? channels[sat.second] : 0);
            if (bands.empty() || bands.front().code.empty()) continue;
            double last = NONE;
            for (std::size_t i = 0; i < records.size(); ++i) {
                const ObsValue* p = find(*records[i].obs, bands.front().code);
                const double    v = p ? p->value - phaseMetres(records[i], bands.front()) : NONE;
                if (i > 0 && records[i].epoch == records[i - 1].epoch + 1 && std::isfinite(v - last))
                    steps2[records[i].epoch].push_back((v - last) / LIGHT);
                last = v;
            }
        }
        for (std::size_t i = 1; i < epochs.size(); ++i) {
            const double m = steps2[i].size() >= 3 ? median(steps2[i]) : 0.0;
            if (std::abs(m) > CLOCK_JUMP_S) codeJump[i] = m;
        }
    }
    std::deque<double> drifts;
    for (std::size_t i = 1; i < epochs.size(); ++i) {
        const double dt   = seconds(i) - seconds(i - 1);
        const double step = out.epochs[i].clockS - out.epochs[i - 1].clockS;
        double       jump = codeJump[i];
        if (std::isfinite(step) && dt <= MAX_BRIDGE_S) {
            const double drift = drifts.empty() ? 0.0 : median({drifts.begin(), drifts.end()});
            const double rest  = step - drift * dt;
            if (std::abs(rest) > CLOCK_JUMP_S) {
                if (jump == 0.0) jump = rest;
            } else {
                drifts.push_back(step / dt);
                if (drifts.size() > RATE_MEMORY) drifts.pop_front();
            }
        }
        if (jump != 0.0) out.clockJumps.push_back({epochs[i]->time, jump * 1000.0, codeJump[i] != 0.0});
    }

    // -- Directions, expected observations ---------------------------------------
    std::map<GnssSystem, SystemQuality> systems;
    std::map<SatKey, std::set<std::string>> namesOf;        // signals of each satellite
    for (const auto& [sat, records] : satellites) {
        SystemQuality& q = systems[sat.first];
        q.system         = sat.first;
        ++q.nSatellites;
        for (const auto& r : records)
            for (const auto& [code, v] : r.obs->obs)
                if (v.valid && v.value != 0.0 && code.size() == 3 && code[0] == 'C') namesOf[sat].insert(code.substr(1));
    }
    std::map<std::pair<GnssSystem, std::string>, SignalQuality> signals;
    for (const auto& [sat, names] : namesOf)
        for (const auto& name : names) {
            auto& s  = signals[{sat.first, name}];
            s.system = sat.first;
            s.name   = name;
        }

    std::optional<Sky> sky;
    if (out.hasElevations) {
        sky.emplace(*nav, std::array<double, 3>{station.x(), station.y(), station.z()});
        for (auto& [sat, records] : satellites)
            for (auto& r : records) r.direction = sky->look(sat, epochs[r.epoch]->time);

        for (auto& [system, q] : systems) {
            for (const int prn : satellitesInNav(*nav, system)) {
                const SatKey sat{system, prn};
                const bool   recorded = satellites.count(sat) > 0;
                bool         inside   = false;
                std::size_t  nVisible = 0;
                for (std::size_t i = 0; i < epochs.size(); ++i) {
                    const Direction d  = sky->look(sat, epochs[i]->time);
                    const bool      up = d.valid && d.elevation >= m_elevMaskDeg;
                    if (up && !inside) out.visible.push_back({satelliteName(system, prn), epochs[i]->time, {}});
                    if (up) { out.visible.back().end = epochs[i]->time; ++nVisible; }
                    inside = up;
                }
                if (recorded) {
                    q.nExpected += nVisible;
                    for (const auto& name : namesOf[sat]) signals[{system, name}].nExpected += nVisible;
                } else if (nVisible > 0) {
                    q.neverTracked.push_back(satelliteName(system, prn));
                }
            }
        }
    }
    const auto overMask = [this, &sky](const Record& r) {
        // Satellites without an ephemeris are not expected either.
        return r.direction.valid ? r.direction.elevation >= m_elevMaskDeg : !sky.has_value();
    };

    // -- Each satellite ----------------------------------------------------------
    std::map<int, int> channels;
    if (nav != nullptr) for (const auto& e : nav->gloEph) channels[e.prn] = e.freqCh;
    for (auto& [sat, records] : satellites) {
        SystemQuality&    q    = systems[sat.first];
        const std::string name = satelliteName(sat.first, sat.second);
        // The wavelength of GLONASS is unknown without the channel from the NAV file.
        std::vector<BandChoice> bands;
        if (sat.first != GnssSystem::GLONASS) bands = chooseBands(records, sat.first, 0);
        else if (channels.count(sat.second) > 0) bands = chooseBands(records, sat.first, channels[sat.second]);

        // Gaps of this satellite and the indicator of the receiver.
        std::vector<Interruption> found;
        std::vector<bool>         reported(records.size(), false), slip(records.size(), false);
        for (std::size_t i = 0; i < records.size(); ++i) {
            Record& r = records[i];
            for (const auto& [code, v] : r.obs->obs)
                if (code[0] == 'L' && v.valid && (v.lli & 1) != 0) reported[i] = true;
            const bool missed = i > 0 && r.epoch > records[i - 1].epoch + 1;
            if (i == 0 || missed || (i > 0 && r.time - records[i - 1].time > GAP_FACTOR * out.intervalS))
                out.tracked.push_back({name, epochs[r.epoch]->time, {}});
            out.tracked.back().end = epochs[r.epoch]->time;
            if (i == 0) { r.breakBefore = true; continue; }
            if (!missed) continue;
            r.breakBefore = true;
            const double duration = r.time - records[i - 1].time;
            bool         newPass  = duration > PASS_GAP_S;
            if (sky) {
                const Direction middle = sky->look(sat, shiftTime(epochs[r.epoch]->time, -0.5 * duration));
                newPass = middle.valid ? middle.elevation < 0.0 : newPass;
            }
            if (!newPass)
                found.push_back({epochs[r.epoch]->time, name, InterruptionKind::GAP, duration,
                                 r.direction.elevation});
        }
        for (std::size_t i = 0; i < records.size(); ++i)
            if (codeJump[records[i].epoch] != 0.0) records[i].breakBefore = true;

        // Slips against the most complete band.
        std::vector<std::vector<double>> phaseJumps;
        for (std::size_t b = 1; b < bands.size(); ++b)
            phaseJumps.push_back(
                findGeometryFreeSlips(records, bands.front(), bands[b], m_cfg.slips.geometryFreeM, slip));
        for (std::size_t i = 0; i < records.size(); ++i)
            if (reported[i] && !records[i].breakBefore) slip[i] = true;
        for (std::size_t b = 1; b < bands.size(); ++b)
            findWideLaneSlips(records, bands.front(), bands[b], m_cfg.slips.wideLaneCycles,
                              out.intervalS, phaseJumps[b - 1], slip);
        for (std::size_t i = 1; i < records.size(); ++i) {
            const bool afterGap = records[i].epoch > records[i - 1].epoch + 1;
            if (!afterGap && (slip[i] || reported[i]))
                found.push_back({epochs[records[i].epoch]->time, name,
                                 reported[i] ? InterruptionKind::REPORTED : InterruptionKind::SLIP, 0.0,
                                 records[i].direction.elevation});
            if (slip[i]) records[i].breakBefore = true;
        }
        const auto nOver = static_cast<std::size_t>(std::count_if(found.begin(), found.end(),
            [&](const Interruption& f) { return f.elevationDeg >= m_elevMaskDeg || !sky; }));
        q.nInterruptions += nOver;
        if (nOver > q.nWorstInterruptions) {
            q.nWorstInterruptions = nOver;
            q.worstSatellite      = name;
        }
        out.interruptions.insert(out.interruptions.end(), found.begin(), found.end());

        // Counts and signal strength.
        std::array<std::size_t, 3> nBands{};        // epochs with no, one, two bands
        bool                       anyDual = false;
        for (const auto& r : records) {
            const bool over = overMask(r);
            std::set<char> both;
            const int cell = r.direction.valid && r.direction.elevation >= 0.0
                ? std::min(static_cast<int>(r.direction.elevation / 5.0), SignalQuality::ELEVATION_BINS - 1)
                      * SignalQuality::AZIMUTH_BINS
                  + std::min(static_cast<int>(r.direction.azimuth / 10.0), SignalQuality::AZIMUTH_BINS - 1)
                : -1;
            for (const auto& signalName : namesOf[sat]) {
                SignalQuality& s     = signals[{sat.first, signalName}];
                const bool     code  = find(*r.obs, "C" + signalName) != nullptr;
                const bool     phase = find(*r.obs, "L" + signalName) != nullptr;
                if (over && code)  ++s.nCode;
                if (over && phase) ++s.nPhase;
                if (code && phase) both.insert(signalName[0]);
                const ObsValue* strength = find(*r.obs, "S" + signalName);
                if (strength == nullptr) continue;
                SignalCell one;
                one.nStrength   = 1;
                one.sumStrength = strength->value;
                if (over) s.overMask.add(one);
                if (r.direction.valid && r.direction.elevation >= HIGH_ELEVATION_DEG) s.high.add(one);
                if (cell >= 0) s.sky[static_cast<std::size_t>(cell)].add(one);
            }
            if (over) ++q.nObserved;
            if (over) ++nBands[std::min<std::size_t>(both.size(), 2)];
            anyDual = anyDual || both.size() >= 2;
        }
        q.nComplete += anyDual ? nBands[2] : nBands[1];
        if (!anyDual) q.singleFrequency.push_back(name);

        // Multipath of each code.
        for (const auto& signalName : namesOf[sat]) {
            const auto own = std::find_if(bands.begin(), bands.end(), [&](const BandChoice& b) {
                return b.phase[1] == signalName[0];
            });
            if (own == bands.end() || bands.size() < 2) continue;
            const BandChoice& other = own == bands.begin() ? bands[1] : bands.front();
            const double      fi2   = own->frequency * own->frequency;
            const double      fj2   = other.frequency * other.frequency;
            SignalQuality&    s     = signals[{sat.first, signalName}];
            std::vector<std::pair<const Record*, double>> arc;
            const auto close = [&]() {
                if (arc.size() >= MIN_ARC_POINTS
                    && arc.back().first->time - arc.front().first->time >= m_cfg.minArcMinutes * 60.0) {
                    // Low satellites would spoil the mean of the arc.
                    double      sum = 0.0;
                    std::size_t n   = 0;
                    for (const auto& [r, v] : arc) if (overMask(*r)) { sum += v; ++n; }
                    if (n >= MIN_ARC_POINTS) {
                        const double mean  = sum / static_cast<double>(n);
                        const double scale = static_cast<double>(n) / static_cast<double>(n - 1);
                        for (const auto& [r, v] : arc) {
                            SignalCell one;
                            one.nMultipath    = 1;
                            one.sumMultipath2 = (v - mean) * (v - mean) * scale;
                            if (overMask(*r)) s.overMask.add(one);
                            if (!r->direction.valid || r->direction.elevation < 0.0) continue;
                            const int e = std::min(static_cast<int>(r->direction.elevation / 5.0),
                                                   SignalQuality::ELEVATION_BINS - 1);
                            const int a = std::min(static_cast<int>(r->direction.azimuth / 10.0),
                                                   SignalQuality::AZIMUTH_BINS - 1);
                            s.sky[static_cast<std::size_t>(e * SignalQuality::AZIMUTH_BINS + a)].add(one);
                        }
                    }
                }
                arc.clear();
            };
            for (const auto& r : records) {
                if (r.breakBefore || (!arc.empty() && r.time - arc.back().first->time > MAX_BRIDGE_S)) close();
                const ObsValue* p  = find(*r.obs, "C" + signalName);
                const double    li = phaseMetres(r, *own), lj = phaseMetres(r, other);
                if (!p || !std::isfinite(li) || !std::isfinite(lj)) continue;
                arc.emplace_back(&r, p->value - li - 2.0 * fj2 / (fi2 - fj2) * (li - lj));
            }
            close();
        }
    }

    std::stable_sort(out.interruptions.begin(), out.interruptions.end(),
                     [](const Interruption& a, const Interruption& b) {
                         return a.time.totalSeconds() < b.time.totalSeconds();
                     });
    for (auto& [key, s] : signals) out.signals.push_back(std::move(s));
    for (auto& [key, q] : systems) out.systems.push_back(std::move(q));
    return out;
}

} // namespace loki::gnss
