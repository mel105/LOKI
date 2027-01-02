#include <loki/gnss/broadcastQuality.hpp>

#include <loki/gnss/antexParser.hpp>
#include <loki/gnss/keplerOrbit.hpp>
#include <loki/gnss/seriesCheck.hpp>
#include <loki/gnss/signalBands.hpp>
#include <loki/gnss/solidTides.hpp>

#include <algorithm>
#include <cmath>
#include <iterator>
#include <limits>
#include <map>
#include <numbers>
#include <optional>

using namespace loki;

namespace loki::gnss {

namespace {

constexpr double LIGHT = 299792458.0;
constexpr double NONE  = std::numeric_limits<double>::quiet_NaN();

/// Longest time from the reference time of a message when it is still used [s].
double longestUse(GnssSystem system)
{
    switch (system) {
        case GnssSystem::GLONASS: return 1800.0;
        case GnssSystem::GALILEO: return 4.0 * 3600.0;
        default:                  return 7200.0;
    }
}

/// Messages of one satellite, the search in the whole file would be slow.
NavFile messagesOf(const NavFile& nav, GnssSystem system, int prn)
{
    NavFile    out;
    const auto take = [prn](const auto& from, auto& to) {
        std::copy_if(from.begin(), from.end(), std::back_inserter(to), [prn](const auto& e) { return e.prn == prn; });
    };
    switch (system) {
        case GnssSystem::GPS:     take(nav.gpsEph, out.gpsEph); break;
        case GnssSystem::QZSS:    take(nav.qzsEph, out.qzsEph); break;
        case GnssSystem::GALILEO: take(nav.galEph, out.galEph); break;
        case GnssSystem::GLONASS: take(nav.gloEph, out.gloEph); break;
        case GnssSystem::BEIDOU:  take(nav.bdsEph, out.bdsEph); break;
        default: break;
    }
    return out;
}

/// Satellites with a common time in the messages. The codes of BeiDou-2 and BeiDou-3 differ by metres.
int clockGroup(GnssSystem system, int prn)
{
    constexpr int FIRST_BDS3 = 19;
    return 2 * static_cast<int>(system) + (system == GnssSystem::BEIDOU && prn >= FIRST_BDS3 ? 1 : 0);
}

/// Point of the antenna that the messages describe: that of the band B3I for BeiDou, of two frequencies for the others.
std::optional<Eigen::Vector3d> messageOffset(const AntennaCalib& antenna, GnssSystem system)
{
    if (system != GnssSystem::BEIDOU) return ionosphereFreeOffset(antenna, system);
    constexpr double MM = 1.0e-3;
    for (const AntennaFreq& f : antenna.freqs)
        if (f.obsCode == "C06") return MM * Eigen::Vector3d(f.pcoN, f.pcoE, f.pcoU);
    return std::nullopt;
}

/**
 * Delay to add to the clock for one frequency to get the one for two. Messages of GPS and Galileo
 * give the clock of two frequencies, those of BeiDou the clock of the band B3I.
 */
double twoFrequencyDelay(GnssSystem system, double groupDelayS)
{
    if (system != GnssSystem::BEIDOU) return groupDelayS;
    const double f1 = bandFrequency(system, '2'), f3 = bandFrequency(system, '6');
    return groupDelayS * (1.0 - f1 * f1 / (f1 * f1 - f3 * f3));
}

/// Clock at a time; products are not interpolated.
double clockAt(const SatelliteClocks& clocks, const std::string& name, double t)
{
    constexpr double SAME_EPOCH_S = 1.0e-3;
    const auto       it           = clocks.find(name);
    if (it == clocks.end()) return NONE;
    const auto at = std::lower_bound(it->second.begin(), it->second.end(), t - SAME_EPOCH_S,
                                     [](const auto& a, double b) { return a.first < b; });
    return at != it->second.end() && at->first < t + SAME_EPOCH_S ? at->second : NONE;
}

/**
 * Mean effect on distances over the visible part of the Earth. The weights depend on the
 * height of the satellite (Montenbruck et al. 2015, GPS Solutions 19, 321-333).
 */
double rangeError(const Eigen::Vector3d& orbit, double clockM, double radius)
{
    constexpr double EARTH = 6371000.0;
    // Mean cosine of the nadir angle over the visible cap gives the weight of the height;
    // the rest of the unit vector is shared by both horizontal directions.
    const double     limit = std::asin(EARTH / radius);
    constexpr int    STEPS = 50;
    double           area = 0.0, up = 0.0, upUp = 0.0;
    const double     end  = std::numbers::pi / 2.0 - limit;     // angle at the centre of the Earth
    for (int i = 0; i < STEPS; ++i) {
        const double c = end * (i + 0.5) / STEPS;
        const double d = std::sqrt(radius * radius + EARTH * EARTH - 2.0 * radius * EARTH * std::cos(c));
        const double w = std::sin(c), n = (radius - EARTH * std::cos(c)) / d;
        area += w;
        up += w * n;
        upUp += w * n * n;
    }
    up /= area;
    upUp /= area;
    const double side  = 0.5 * (1.0 - upUp);
    const double clock = std::isfinite(clockM) ? clockM : 0.0;
    return std::sqrt(upUp * orbit[0] * orbit[0] - 2.0 * up * orbit[0] * clock + clock * clock
                     + side * (orbit[1] * orbit[1] + orbit[2] * orbit[2]));
}

} // namespace

BroadcastQualityResult compareBroadcast(const NavFile& nav, const Sp3File& sp3, const SatelliteClocks& clocks,
                                        const AntexFile* antex, const std::vector<std::string>& constellations)
{
    constexpr double       KM = 1000.0;
    BroadcastQualityResult out;
    struct Track {
        int                                              prn{0};
        std::vector<std::pair<std::size_t, Eigen::Vector3d>> positions;     // epoch, ECEF [m]
    };
    std::map<std::string, std::pair<SatelliteBroadcastQuality, Track>> satellites;
    for (std::size_t i = 0; i < sp3.epochs.size(); ++i) {
        for (const Sp3SatState& s : sp3.epochs[i].satellites) {
            if (s.posMissing || std::find(constellations.begin(), constellations.end(), systemConfigName(s.system))
                                    == constellations.end()) continue;
            const std::string name = satelliteName(s.system, s.prn);
            auto& [q, track]       = satellites[name];
            q.satellite            = name;
            q.system               = s.system;
            track.prn              = s.prn;
            track.positions.emplace_back(i, KM * Eigen::Vector3d(s.x, s.y, s.z));
        }
    }

    std::map<std::string, std::vector<const AntennaCalib*>> antennas;
    if (antex != nullptr)
        for (const AntennaCalib& a : antex->antennas)
            if (a.satellite) antennas[a.serialNo].push_back(&a);

    std::map<std::pair<std::size_t, int>, std::vector<double>> common;            // epoch, group: clock differences [m]
    std::map<std::string, std::vector<std::pair<std::size_t, double>>> radii;     // epoch, distance of the satellite
    for (auto& [name, entry] : satellites) {
        auto& [q, track]   = entry;
        const NavFile own  = messagesOf(nav, q.system, track.prn);
        const auto&   list = track.positions;
        for (std::size_t i = 0; i < list.size(); ++i) {
            const auto& [epoch, position] = list[i];
            const GpsTime&         t      = sp3.epochs[epoch].time;
            const BroadcastMessage m      = KeplerOrbit::message(own, q.system, track.prn, t);
            ++q.nEpochs;
            if (!m.found || std::abs(m.ageS) > longestUse(q.system)) { ++q.nWithoutMessage; continue; }
            if (!m.healthy) { ++q.nUnhealthy; continue; }
            const SatState b = KeplerOrbit::compute(own, q.system, track.prn, t);
            if (!b.valid) { ++q.nWithoutMessage; continue; }

            // Flight in the inertial system, from the message one second before and after.
            constexpr double EARTH_RATE = 7.292115e-5;
            const SatState   before = KeplerOrbit::compute(own, q.system, track.prn, GpsTime{t.week, t.sow - 1.0});
            const SatState   after  = KeplerOrbit::compute(own, q.system, track.prn, GpsTime{t.week, t.sow + 1.0});
            Eigen::Vector3d  speed  = 0.5 * Eigen::Vector3d(after.x - before.x, after.y - before.y, after.z - before.z);
            speed += Eigen::Vector3d(0.0, 0.0, EARTH_RATE).cross(position);

            Eigen::Vector3d antenna = position;
            if (const auto it = antennas.find(name); it != antennas.end()) {
                for (const AntennaCalib* a : it->second) {
                    if (!a->isValidAt(t.totalSeconds())) continue;
                    if (const auto offset = messageOffset(*a, q.system)) {
                        const auto sun = SolidTidesModel::sunEcef(t.week, t.sow);
                        antenna += satelliteAxes(position, {sun[0], sun[1], sun[2]}) * *offset;
                        out.antennas = true;
                    }
                    break;
                }
            }

            BroadcastError        e;
            const Eigen::Vector3d up     = position.normalized();
            const Eigen::Vector3d across = position.cross(speed).normalized();
            const Eigen::Vector3d d      = Eigen::Vector3d(b.x, b.y, b.z) - antenna;
            e.time                       = t;
            e.orbit                      = {d.dot(up), d.dot(across.cross(up)), d.dot(across)};
            // Precise clocks have no relativistic effect of the ellipse and belong to two frequencies.
            const double relativity = q.system == GnssSystem::GLONASS ? 0.0 : -2.0 * position.dot(speed) / (LIGHT * LIGHT);
            e.clockM = LIGHT * (b.clkBias + twoFrequencyDelay(q.system, m.groupDelayS) - relativity - clockAt(clocks, name, t.totalSeconds()));
            if (std::isfinite(e.clockM)) common[{epoch, clockGroup(q.system, track.prn)}].push_back(e.clockM);
            radii[name].emplace_back(epoch, position.norm());
            q.errors.push_back(e);
        }
    }

    std::map<std::pair<std::size_t, int>, double> middle;
    for (const auto& [key, values] : common) middle[key] = medianOf(values);
    for (auto& [name, entry] : satellites) {
        SatelliteBroadcastQuality& q = entry.first;
        Eigen::Vector3d            squares = Eigen::Vector3d::Zero();
        double                     range = 0.0, clock = 0.0;
        std::size_t                nClocks = 0, nRanges = 0;
        for (std::size_t i = 0; i < q.errors.size(); ++i) {
            BroadcastError& e           = q.errors[i];
            const auto& [epoch, radius] = radii[name][i];
            if (std::isfinite(e.clockM)) {
                e.clockM -= middle[{epoch, clockGroup(q.system, entry.second.prn)}];
                clock += e.clockM * e.clockM;
                ++nClocks;
            }
            squares += e.orbit.cwiseAbs2();
            // Without any clocks the effect of the orbit alone is given.
            e.rangeM = std::isfinite(e.clockM) || clocks.empty() ? rangeError(e.orbit, e.clockM, radius) : NONE;
            if (!std::isfinite(e.rangeM)) continue;
            range += e.rangeM * e.rangeM;
            ++nRanges;
            q.worstRangeM = std::max(q.worstRangeM, e.rangeM);
        }
        const auto n = static_cast<double>(q.errors.size());
        q.orbitRms   = q.errors.empty() ? Eigen::Vector3d::Constant(NONE) : Eigen::Vector3d((squares / n).cwiseSqrt());
        q.rangeRmsM  = nRanges == 0 ? NONE : std::sqrt(range / static_cast<double>(nRanges));
        q.clockRmsM  = nClocks == 0 ? NONE : std::sqrt(clock / static_cast<double>(nClocks));
        out.satellites.push_back(std::move(q));
    }
    return out;
}

} // namespace loki::gnss
