#include <loki/gnss/stationTec.hpp>

#include "skyTable.hpp"

#include <loki/core/exceptions.hpp>
#include <loki/gnss/obsQuality.hpp>
#include <loki/gnss/signalBands.hpp>

#include <algorithm>
#include <cmath>
#include <optional>
#include <set>

using namespace loki;

namespace loki::gnss {

namespace {

constexpr double LIGHT          = 299792458.0;          // [m/s]
constexpr double NS             = 1.0e-9;
constexpr double EARTH_KM       = 6371.0;               // sphere of IONEX
constexpr double MSLM_HEIGHT_KM = 506.7, MSLM_ALPHA = 0.9782;
constexpr double TECU_TERM      = 40.308e16;            // [m Hz^2 / TECU]
constexpr double RATE_STEP_S    = 30.0;                 // shortest step of rates of TEC, usual for ROTI
constexpr double MAX_RATE_STEP_S = 60.0;
constexpr std::size_t MIN_RATES = 4;                    // in a window of ROTI
constexpr double GAP_FACTOR     = 1.5;
constexpr double MULTIPATH_S    = 600.0;                // codes of one satellite are independent after this time
constexpr double LANE_SPAN_S    = 600.0;                // a slip moves the mean of the wide lane over this time ...
constexpr double LANE_JUMP      = 0.5;                  // ... by a whole cycle, the ionosphere does not move it at all
constexpr std::size_t LANE_POINTS = 10;                 // for a reliable mean
constexpr double MIN_LEVEL_TECU = 0.3;
constexpr double PAIR_SHARE     = 0.9;                  // a preferred pair needs this part of the best count
constexpr double POSITION_MIN_M = 1.0e6;

// Adjustment. Distances from the station are in units of 10 deg.
constexpr double DISTANCE_DEG   = 10.0;
constexpr int    TERMS          = 6;                    // 1, north, east and their products
constexpr double KNOWN_BIAS_TECU = 0.001;
constexpr double SAMPLE_TECU    = 0.5;                  // the surface describes vertical TEC so well
constexpr std::array<double, TERMS> CHANGE{6.0, 4.0, 4.0, 2.0, 2.0, 2.0};         // [TECU / sqrt(h)]
constexpr std::array<double, TERMS> SIZE{100.0, 30.0, 30.0, 5.0, 5.0, 5.0};       // [TECU], expected at most

/// Codes that can be combined, the preferred ones first.
struct SignalOptions {
    std::vector<std::string> first, second;
};

SignalOptions optionsOf(GnssSystem system)
{
    if (system == GnssSystem::GPS)
        return {{"C1C", "C1W", "C1P"}, {"C2W", "C2P", "C2L", "C2S", "C2X"}};
    return {{"C1C", "C1X"}, {"C5Q", "C5X"}};
}

double value(const SatObs& s, const std::string& code)
{
    const auto it = s.obs.find(code);
    return it != s.obs.end() && it->second.valid ? it->second.value : 0.0;
}

/// Signals used for a constellation.
struct Pair {
    std::string code1, code2, phase1, phase2;
    double      f1{0.0}, f2{0.0};
    std::size_t count{0};
};

/// Phase measured with a code; another tracking mode of the band when there is none.
std::string phaseFor(const std::string& code, const std::map<std::string, std::size_t>& counts)
{
    const std::string own = "L" + code.substr(1);
    if (counts.count(own) > 0) return own;
    std::string best;
    std::size_t most = 0;
    for (const auto& [name, n] : counts)
        if (name[0] == 'L' && name[1] == code[1] && n > most) { best = name; most = n; }
    return best;
}

std::optional<Pair> choosePair(const ObsFile& obs, GnssSystem system)
{
    std::map<std::string, std::size_t>                         counts;
    std::map<std::pair<std::string, std::string>, std::size_t> both;
    const SignalOptions                                        options = optionsOf(system);
    for (const auto& ep : obs.epochs)
        for (const auto& s : ep.satellites) {
            if (s.system != system) continue;
            for (const auto& [code, v] : s.obs)
                if (v.valid && v.value != 0.0 && code.size() == 3) ++counts[code];
            for (const auto& a : options.first)
                for (const auto& b : options.second)
                    if (value(s, a) != 0.0 && value(s, b) != 0.0) ++both[{a, b}];
        }
    std::size_t most = 0;
    for (const auto& [names, n] : both) most = std::max(most, n);
    if (most == 0) return std::nullopt;
    for (const auto& a : options.first)
        for (const auto& b : options.second) {
            const auto it = both.find({a, b});
            if (it == both.end() || static_cast<double>(it->second) < PAIR_SHARE * static_cast<double>(most)) continue;
            Pair p{a, b, phaseFor(a, counts), phaseFor(b, counts), bandFrequency(system, a[1]),
                   bandFrequency(system, b[1]), it->second};
            if (!p.phase1.empty() && !p.phase2.empty()) return p;
        }
    return std::nullopt;
}

/// One epoch of a satellite.
struct Point {
    GpsTime   time;
    Direction direction;
    double    code {0.0};       // slant TEC from the codes [TECU], with the bias of the receiver
    double    phase{0.0};       // the same from the phases, with an unknown constant
    double    lane {0.0};       // Melbourne-Wubbena combination [cycles], without the ionosphere
};

/// True when the jump of the phases before points[i] is a cycle slip and not a fast change of the ionosphere.
/// A slip moves the wide lane by whole cycles. Without enough data for the test it is taken as a slip.
/// The same slip on both frequencies is not seen, its error is under 1 TECU for one or two cycles.
bool isSlip(const std::vector<Point>& points, const std::vector<bool>& start, std::size_t i)
{
    const double now = points[i].time.totalSeconds();
    double       before = 0.0, after = 0.0;
    std::size_t  nBefore = 0, nAfter = 0;
    for (std::size_t k = i; k > 0 && !start[k] && now - points[k - 1].time.totalSeconds() <= LANE_SPAN_S; --k) {
        before += points[k - 1].lane - points[i].lane;
        ++nBefore;
    }
    for (std::size_t k = i; k < points.size() && (k == i || !start[k])
                            && points[k].time.totalSeconds() - now < LANE_SPAN_S; ++k) {
        after += points[k].lane - points[i].lane;
        ++nAfter;
    }
    if (std::min(nBefore, nAfter) < LANE_POINTS) return true;
    return std::abs(after / static_cast<double>(nAfter) - before / static_cast<double>(nBefore)) > LANE_JUMP;
}

double geocentric(const Eigen::Vector3d& p) { return std::atan2(p.z(), std::hypot(p.x(), p.y())) / SKY_TO_RAD; }

} // namespace

PiercePoint piercePoint(double latDeg, double lonDeg, double elevationDeg, double azimuthDeg, double heightKm)
{
    const double zenith = (90.0 - elevationDeg) * SKY_TO_RAD;
    const double angle  = zenith - std::asin(EARTH_KM / (EARTH_KM + heightKm) * std::sin(zenith));
    const double lat = latDeg * SKY_TO_RAD, az = azimuthDeg * SKY_TO_RAD;
    const double sinLat = std::sin(lat) * std::cos(angle) + std::cos(lat) * std::sin(angle) * std::cos(az);
    const double east   = std::sin(angle) * std::sin(az);
    const double north  = std::cos(lat) * std::cos(angle) - std::sin(lat) * std::sin(angle) * std::cos(az);
    double       lon    = lonDeg + std::atan2(east, north) / SKY_TO_RAD;
    if (lon > 180.0) lon -= 360.0;
    if (lon <= -180.0) lon += 360.0;
    return {std::asin(std::clamp(sinLat, -1.0, 1.0)) / SKY_TO_RAD, lon};
}

double ionoMapping(double elevationDeg, double heightKm, bool modified)
{
    const double zenith = (90.0 - elevationDeg) * SKY_TO_RAD;
    const double height = modified ? MSLM_HEIGHT_KM : heightKm;
    const double s      = EARTH_KM / (EARTH_KM + height) * std::sin(modified ? MSLM_ALPHA * zenith : zenith);
    return 1.0 / std::sqrt(1.0 - s * s);
}

double metresPerTecu(double firstHz, double secondHz)
{
    return TECU_TERM * (1.0 / (secondHz * secondHz) - 1.0 / (firstHz * firstHz));
}

StationTec::StationTec(IonoConfig cfg, std::vector<std::string> systems, double elevMaskDeg)
    : m_cfg(std::move(cfg)), m_systems(std::move(systems)), m_elevMaskDeg(elevMaskDeg)
{}

StationTecResult StationTec::compute(const ObsFile& obs, const NavFile& nav, const OsbFile& osb,
                                     const std::map<GnssSystem, double>& biasNs) const
{
    StationTecResult out;

    // -- Signals -------------------------------------------------------------------------
    std::map<GnssSystem, Pair> pairs;
    for (const GnssSystem system : {GnssSystem::GPS, GnssSystem::GALILEO}) {
        if (std::find(m_systems.begin(), m_systems.end(), systemConfigName(system)) == m_systems.end()) continue;
        if (const auto p = choosePair(obs, system)) pairs[system] = *p;
    }
    if (pairs.empty()) throw DataException("The OBS file has no code and phase on two frequencies of the constellations.");
    // Other tracking modes of a band can go on when the used one slips, so only the used ones are checked.
    ObsFile used;
    used.receiver = obs.receiver;
    used.interval = obs.interval;
    for (const auto& ep : obs.epochs) {
        ObsEpoch e{ep.time, ep.epochFlag, 0, {}};
        for (const auto& s : ep.satellites) {
            const auto it = pairs.find(s.system);
            if (it == pairs.end()) continue;
            SatObs kept = s;
            const Pair& p = it->second;
            std::erase_if(kept.obs, [&p](const auto& o) {
                return o.first != p.code1 && o.first != p.code2 && o.first != p.phase1 && o.first != p.phase2;
            });
            e.satellites.push_back(std::move(kept));
        }
        used.epochs.push_back(std::move(e));
    }

    // -- Interruptions of the phase and the position ------------------------------------
    const ObsQualityResult quality = ObsQuality(GnssQcConfig{}, m_systems, m_elevMaskDeg).analyze(used, &nav);
    out.intervalS = quality.intervalS;
    out.fromCodes = quality.hasPosition;
    out.position  = quality.hasPosition
                      ? quality.position
                      : std::array<double, 3>{obs.receiver.approxX, obs.receiver.approxY, obs.receiver.approxZ};
    const Eigen::Vector3d station(out.position[0], out.position[1], out.position[2]);
    if (station.norm() < POSITION_MIN_M)
        throw DataException("The position of the station is not in the header and could not be computed from the codes.");
    const auto geod = geodesy::ecef2geod({out.position[0], out.position[1], out.position[2]},
                                         math::makeEllipsoid(math::EllipsoidModel::WGS84));
    out.latDeg           = geod.lat;
    out.lonDeg           = geod.lon;
    out.heightM          = geod.h;
    out.geocentricLatDeg = geocentric(station);
    std::map<std::string, std::set<double>> breaks;
    std::map<std::string, std::set<double>> jumps;      // a slip or a fast change of the ionosphere
    for (const auto& i : quality.interruptions) {
        (i.kind == InterruptionKind::SLIP ? jumps : breaks)[i.satellite].insert(i.time.totalSeconds());
        if (i.kind != InterruptionKind::SLIP && i.elevationDeg >= m_elevMaskDeg) ++out.nInterruptions;
    }

    // -- TEC of every epoch ----------------------------------------------------------------
    Sky                                  sky(nav, out.position);
    std::map<SatKey, std::vector<Point>> satellites;
    std::set<std::string>                unknown;
    for (const auto& ep : obs.epochs)
        for (const auto& s : ep.satellites) {
            const auto it = pairs.find(s.system);
            if (it == pairs.end()) continue;
            const Pair&  p  = it->second;
            const double c1 = value(s, p.code1), c2 = value(s, p.code2);
            const double l1 = value(s, p.phase1), l2 = value(s, p.phase2);
            if (c1 == 0.0 || c2 == 0.0 || l1 == 0.0 || l2 == 0.0) continue;
            const Direction d = sky.look({s.system, s.prn}, ep.time);
            if (!d.valid || d.elevation < m_elevMaskDeg) continue;
            if (!osb.hasBias(s.system, s.prn, p.code1) || !osb.hasBias(s.system, s.prn, p.code2)) {
                unknown.insert(satelliteName(s.system, s.prn));
                continue;
            }
            const double bias  = osb.getBiasNs(s.system, s.prn, p.code2) - osb.getBiasNs(s.system, s.prn, p.code1);
            const double scale = metresPerTecu(p.f1, p.f2);
            satellites[{s.system, s.prn}].push_back(
                {ep.time, d, (c2 - c1 - bias * NS * LIGHT) / scale, (l1 * LIGHT / p.f1 - l2 * LIGHT / p.f2) / scale,
                 l1 - l2 - (p.f1 * c1 + p.f2 * c2) / (p.f1 + p.f2) * (p.f1 - p.f2) / LIGHT});
        }
    out.withoutBias.assign(unknown.begin(), unknown.end());

    // -- Parts without an interruption --------------------------------------------------------
    const bool modified = m_cfg.mapping == "mslm";
    const auto addArc   = [&](const SatKey& sat, const std::vector<Point>& points) {
        const double length = points.back().time.totalSeconds() - points.front().time.totalSeconds();
        if (length < 60.0 * m_cfg.minArcMin) {
            ++out.nShortArcs;
            return;
        }
        TecArc arc;
        arc.system    = sat.first;
        arc.prn       = sat.second;
        arc.satellite = satelliteName(sat.first, sat.second);
        arc.start     = points.front().time;
        arc.end       = points.back().time;
        // Low satellites have noisy codes.
        double sum = 0.0, weights = 0.0, squares = 0.0;
        for (const auto& p : points) {
            const double w = std::pow(std::sin(p.direction.elevation * SKY_TO_RAD), 2);
            sum += w * (p.code - p.phase);
            weights += w;
        }
        const double level = sum / weights;
        for (const auto& p : points)
            squares += std::pow(std::sin(p.direction.elevation * SKY_TO_RAD) * (p.code - p.phase - level), 2);
        arc.codeScatterTecu = std::sqrt(squares / weights);
        arc.levelSigmaTecu  = std::max(MIN_LEVEL_TECU, arc.codeScatterTecu / std::sqrt(std::max(1.0, length / MULTIPATH_S)));

        // One sample in each window, and the scatter of rates in it.
        const auto windowOf = [this](const Point& p) { return std::floor(p.time.totalSeconds() / m_cfg.sampleS); };
        for (std::size_t i = 0; i < points.size();) {
            const double w = windowOf(points[i]), middle = (w + 0.5) * m_cfg.sampleS;
            std::size_t  end = i, best = i;
            std::vector<double> rates;
            // The first rate reaches to the previous window.
            std::size_t from = i > 0 ? i - 1 : i;
            for (; end < points.size() && windowOf(points[end]) == w; ++end) {
                const double t = points[end].time.totalSeconds();
                if (std::abs(t - middle) < std::abs(points[best].time.totalSeconds() - middle)) best = end;
                const double step = t - points[from].time.totalSeconds();
                if (step < RATE_STEP_S - 1.0e-3) continue;
                if (step <= MAX_RATE_STEP_S) rates.push_back((points[end].phase - points[from].phase) * 60.0 / step);
                from = end;
            }
            const Point& p = points[best];
            TecSample    s;
            s.time         = p.time;
            s.elevationDeg = p.direction.elevation;
            s.azimuthDeg   = p.direction.azimuth;
            s.pierce   = piercePoint(out.geocentricLatDeg, out.lonDeg, s.elevationDeg, s.azimuthDeg, m_cfg.shellHeightKm);
            s.mapping  = ionoMapping(s.elevationDeg, m_cfg.shellHeightKm, modified);
            s.stecTecu = p.phase + level;
            if (rates.size() >= MIN_RATES) {
                double mean = 0.0, sq = 0.0;
                for (const double r : rates) mean += r / static_cast<double>(rates.size());
                for (const double r : rates) sq += (r - mean) * (r - mean);
                s.roti = std::sqrt(sq / static_cast<double>(rates.size() - 1));
            }
            arc.samples.push_back(s);
            i = end;
        }
        out.arcs.push_back(std::move(arc));
    };
    for (auto& [sat, points] : satellites) {
        std::stable_sort(points.begin(), points.end(), [](const Point& a, const Point& b) {
            return a.time.totalSeconds() < b.time.totalSeconds();
        });
        points.erase(std::unique(points.begin(), points.end(), [](const Point& a, const Point& b) {
            return a.time.totalSeconds() == b.time.totalSeconds();      // written twice
        }), points.end());
        const std::string name    = satelliteName(sat.first, sat.second);
        const auto        between = [&points](const std::set<double>& times, std::size_t i) {
            const auto it = times.upper_bound(points[i - 1].time.totalSeconds());
            return it != times.end() && *it <= points[i].time.totalSeconds();
        };
        std::vector<bool> start(points.size(), false);                  // the phase does not continue from the last point
        for (std::size_t i = 1; i < points.size(); ++i)
            start[i] = points[i].time.totalSeconds() - points[i - 1].time.totalSeconds() > GAP_FACTOR * out.intervalS
                    || between(breaks[name], i);
        std::vector<std::size_t> slips;
        for (std::size_t i = 1; i < points.size(); ++i) {
            if (start[i] || !between(jumps[name], i)) continue;
            if (isSlip(points, start, i)) slips.push_back(i);
            else ++out.nFastChanges;
        }
        for (const std::size_t i : slips) start[i] = true;
        out.nInterruptions += slips.size();
        for (std::size_t i = 0; i < points.size();) {
            std::size_t end = i + 1;
            while (end < points.size() && !start[end]) ++end;
            addArc(sat, {points.begin() + static_cast<std::ptrdiff_t>(i), points.begin() + static_cast<std::ptrdiff_t>(end)});
            i = end;
        }
    }
    if (out.arcs.empty())
        throw DataException("No satellite has two frequencies with known biases for " + std::to_string(
                                static_cast<int>(m_cfg.minArcMin)) + " min without an interruption.");
    for (const auto& [system, p] : pairs) {
        if (std::none_of(out.arcs.begin(), out.arcs.end(), [&](const TecArc& a) { return a.system == system; })) continue;
        const auto known = biasNs.find(system);
        out.biases.push_back({system, p.code1, p.code2, known != biasNs.end() ? known->second : 0.0, 0.0,
                              LIGHT * NS / metresPerTecu(p.f1, p.f2), known != biasNs.end()});
    }
    _adjust(out);
    return out;
}

void StationTec::_adjust(StationTecResult& r) const
{
    double first = std::numeric_limits<double>::infinity(), last = -first;
    for (const auto& a : r.arcs) {
        first = std::min(first, a.samples.front().time.totalSeconds());
        last  = std::max(last, a.samples.back().time.totalSeconds());
    }
    const double step   = 60.0 * m_cfg.nodeMin;
    const double origin = std::floor(first / step) * step;
    const int    nodes  = static_cast<int>(std::ceil((last - origin) / step)) + 1;
    const int    nBias = static_cast<int>(r.biases.size()), nArcs = static_cast<int>(r.arcs.size());
    const int    biasAt = nodes * TERMS, arcsAt = biasAt + nBias, n = arcsAt + nArcs;

    Eigen::MatrixXd normal = Eigen::MatrixXd::Zero(n, n);
    Eigen::VectorXd right  = Eigen::VectorXd::Zero(n);
    const auto      prior  = [&normal](int i, double sigma) { normal(i, i) += 1.0 / (sigma * sigma); };

    // Row of a sample: its surface at two nodes, the bias of the receiver and the level of the arc.
    constexpr int ROW = 2 * TERMS + 2;
    struct Row {
        std::array<int, ROW>    at{};
        std::array<double, ROW> a{};
    };
    const auto biasOf = [&r](GnssSystem system) {
        int k = 0;
        while (r.biases[static_cast<std::size_t>(k)].system != system) ++k;
        return k;
    };
    const auto rowOf = [&](int arc, const TecSample& s) {
        const double position = (s.time.totalSeconds() - origin) / step;
        const int    node     = std::min(static_cast<int>(position), std::max(0, nodes - 2));
        const double f        = position - node;
        double       east     = s.pierce.lonDeg - r.lonDeg;
        if (east > 180.0) east -= 360.0;
        if (east < -180.0) east += 360.0;
        const double x = (s.pierce.latDeg - r.geocentricLatDeg) / DISTANCE_DEG;
        const double y = east * std::cos(r.geocentricLatDeg * SKY_TO_RAD) / DISTANCE_DEG;
        const std::array<double, TERMS> terms{1.0, x, y, x * x, x * y, y * y};
        Row row;
        for (int k = 0; k < TERMS; ++k) {
            const auto i = static_cast<std::size_t>(k);
            row.at[i]         = node * TERMS + k;
            row.a[i]          = s.mapping * (1.0 - f) * terms[i];
            row.at[i + TERMS] = std::min(node + 1, nodes - 1) * TERMS + k;
            row.a[i + TERMS]  = nodes > 1 ? s.mapping * f * terms[i] : 0.0;
        }
        row.at[ROW - 2] = biasAt + biasOf(r.arcs[static_cast<std::size_t>(arc)].system);
        row.a[ROW - 2]  = 1.0;
        row.at[ROW - 1] = arcsAt + arc;
        row.a[ROW - 1]  = 1.0;
        return row;
    };
    for (int k = 0; k < nArcs; ++k) {
        const TecArc& arc = r.arcs[static_cast<std::size_t>(k)];
        for (const auto& s : arc.samples) {
            const Row    row    = rowOf(k, s);
            const double weight = 1.0 / std::pow(SAMPLE_TECU * s.mapping, 2);
            for (std::size_t i = 0; i < ROW; ++i) {
                right(row.at[i]) += weight * row.a[i] * s.stecTecu;
                for (std::size_t j = 0; j < ROW; ++j) normal(row.at[i], row.at[j]) += weight * row.a[i] * row.a[j];
            }
        }
        prior(arcsAt + k, arc.levelSigmaTecu);
    }
    for (int k = 0; k < nBias; ++k) {
        const auto& b = r.biases[static_cast<std::size_t>(k)];
        if (!b.given) continue;
        prior(biasAt + k, KNOWN_BIAS_TECU);
        right(biasAt + k) -= b.ns * b.tecuPerNs / (KNOWN_BIAS_TECU * KNOWN_BIAS_TECU);
    }
    for (int i = 0; i < nodes; ++i)
        for (int k = 0; k < TERMS; ++k) {
            const auto t  = static_cast<std::size_t>(k);
            const int  at = i * TERMS + k;
            prior(at, SIZE[t]);
            if (i == 0) continue;
            const double w = 1.0 / (CHANGE[t] * CHANGE[t] * step / 3600.0);
            normal(at, at) += w;
            normal(at - TERMS, at - TERMS) += w;
            normal(at, at - TERMS) -= w;
            normal(at - TERMS, at) -= w;
        }

    const Eigen::LDLT<Eigen::MatrixXd> solver(normal);
    const Eigen::VectorXd              x   = solver.solve(right);
    const Eigen::MatrixXd              cov = solver.solve(Eigen::MatrixXd::Identity(n, n));
    if (solver.info() != Eigen::Success || !x.allFinite())
        throw AlgorithmException("The adjustment of TEC failed.");

    double      squares = 0.0;
    std::size_t count   = 0;
    for (int k = 0; k < nArcs; ++k) {
        TecArc&      arc  = r.arcs[static_cast<std::size_t>(k)];
        const double bias = x(biasAt + biasOf(arc.system));
        arc.levelChangeTecu = -x(arcsAt + k);
        for (auto& s : arc.samples) {
            const Row row  = rowOf(k, s);
            double    fits = 0.0;
            for (std::size_t i = 0; i < ROW; ++i) fits += row.a[i] * x(row.at[i]);
            squares += std::pow(s.stecTecu - fits, 2);
            ++count;
            s.stecTecu -= bias + x(arcsAt + k);
            s.vtecTecu = s.stecTecu / s.mapping;
        }
    }
    r.residualTecu = std::sqrt(squares / static_cast<double>(count));
    for (int k = 0; k < nBias; ++k) {
        auto& b   = r.biases[static_cast<std::size_t>(k)];
        if (b.given) continue;
        b.ns      = -x(biasAt + k) / b.tecuPerNs;
        b.sigmaNs = std::sqrt(cov(biasAt + k, biasAt + k)) / b.tecuPerNs;
    }
    const double eastScale = std::cos(r.geocentricLatDeg * SKY_TO_RAD);
    for (int i = 0; i < nodes; ++i) {
        const int at = i * TERMS;
        ZenithTec z;
        z.time      = shiftTime(GpsTime{}, origin + i * step);
        z.vtecTecu  = x(at);
        z.sigmaTecu = std::sqrt(cov(at, at));
        z.northTecu = x(at + 1) / DISTANCE_DEG;
        z.eastTecu  = x(at + 2) / DISTANCE_DEG * eastScale;
        for (const auto& a : r.arcs)
            for (const auto& s : a.samples)
                if (std::abs(s.time.totalSeconds() - z.time.totalSeconds()) <= 0.5 * step) ++z.nSamples;
        r.zenith.push_back(z);
    }
    // Nodes at the ends can be outside the data.
    std::erase_if(r.zenith, [](const ZenithTec& z) { return z.nSamples == 0; });
}

} // namespace loki::gnss
