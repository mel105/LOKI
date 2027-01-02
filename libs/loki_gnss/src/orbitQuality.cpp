#include <loki/gnss/orbitQuality.hpp>

#include <loki/core/exceptions.hpp>
#include <loki/geodesy/orbitFit.hpp>
#include <loki/gnss/seriesCheck.hpp>
#include <loki/gnss/signalBands.hpp>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <exception>
#include <limits>
#include <map>
#include <memory>
#include <thread>
#include <utility>

using namespace loki;

namespace loki::gnss {

namespace {

constexpr double DAY_S = 86400.0;

/// Positions of one satellite.
struct Track {
    std::vector<std::size_t>     epochs;        ///< Indices of epochs.
    std::vector<double>          times;         ///< [s] from the first epoch.
    std::vector<Eigen::Vector3d> positions;     ///< GCRS [m].
};

/// Leaves the values with the given indices out.
template <typename T>
void removeAt(std::vector<T>& list, const std::vector<std::size_t>& indices)
{
    for (auto it = indices.rbegin(); it != indices.rend(); ++it)
        list.erase(list.begin() + static_cast<std::ptrdiff_t>(*it));
}

/// Looks for wrong values, notes them and removes them from the track.
bool cleanTrack(Track& track, std::vector<Eigen::Vector3d>& values, const WrongValueSearch& search,
                const std::vector<GpsTime>& epochs, std::vector<WrongPosition>& wrong)
{
    std::vector<std::size_t> indices;
    for (const WrongValue& w : findWrongValues(track.times, values, search)) {
        indices.push_back(w.index);
        wrong.push_back({epochs[track.epochs[w.index]], w.error.norm()});
    }
    removeAt(track.epochs, indices);
    removeAt(track.times, indices);
    removeAt(track.positions, indices);
    removeAt(values, indices);
    return !indices.empty();
}

} // namespace

double SatelliteOrbitQuality::rmsM() const
{
    return points.empty() ? std::numeric_limits<double>::quiet_NaN() : rms.norm();
}

OrbitQuality::OrbitQuality(double wrongPositionM, std::vector<std::string> constellations)
    : m_wrongPositionM(wrongPositionM), m_constellations(std::move(constellations))
{
    if (wrongPositionM <= 0.0) throw DataException("OrbitQuality: the limit of wrong positions must be > 0.");
}

OrbitQualityResult OrbitQuality::analyze(const Sp3File& sp3) const
{
    constexpr double KM = 1000.0;
    OrbitQualityResult out;

    // -- Epochs in the order of time ------------------------------------------------
    std::vector<const Sp3Epoch*> epochs;
    std::vector<double>          times;
    for (const Sp3Epoch& e : sp3.epochs) {
        if (!epochs.empty() && e.time.totalSeconds() <= epochs.back()->time.totalSeconds()) {
            ++out.nDisorderedEpochs;
            continue;
        }
        epochs.push_back(&e);
        out.epochs.push_back(e.time);
        times.push_back(e.time.totalSeconds() - epochs.front()->time.totalSeconds());
    }
    if (epochs.size() < 2) throw DataException("The SP3 file has less than two epochs.");
    out.intervalS        = commonInterval(times);
    const auto position  = [&](std::size_t epoch) {     // in a file without missing epochs
        return static_cast<std::size_t>(std::llround(times[epoch] / out.intervalS));
    };
    out.nExpectedEpochs  = position(epochs.size() - 1) + 1;
    for (std::size_t i = 1; i < epochs.size(); ++i)
        if (const std::size_t step = position(i) - position(i - 1); step > 1)
            out.gaps.push_back({out.epochs[i - 1], out.epochs[i], step - 1});

    const auto sky = [&](std::size_t epoch) {
        return geodesy::SkyTime::fromGpsWeek(out.epochs[epoch].week, out.epochs[epoch].sow);
    };
    const auto earth = std::make_shared<const geodesy::EarthOrientation>(sky(0), sky(epochs.size() - 1));
    std::vector<Eigen::Matrix3d> toSky;
    for (std::size_t i = 0; i < epochs.size(); ++i) toSky.push_back(earth->toEarth(sky(i)).transpose());

    // -- Positions of satellites ----------------------------------------------------
    std::map<std::string, std::pair<SatelliteOrbitQuality, Track>> satellites;
    for (std::size_t i = 0; i < epochs.size(); ++i) {
        for (const Sp3SatState& s : epochs[i]->satellites) {
            if (std::find(m_constellations.begin(), m_constellations.end(), systemConfigName(s.system))
                == m_constellations.end()) continue;
            const std::string name = satelliteName(s.system, s.prn);
            auto& [q, track]       = satellites[name];
            q.satellite            = name;
            q.system               = s.system;
            if (s.posMissing || (!track.epochs.empty() && track.epochs.back() == i)) continue;
            if (s.orbitPredicted) ++q.nPredicted;
            if (s.maneuver) ++q.nManeuvers;
            track.epochs.push_back(i);
            track.times.push_back(times[i]);
            track.positions.push_back(toSky[i] * (KM * Eigen::Vector3d(s.x, s.y, s.z)));
        }
    }

    const auto check = [&](SatelliteOrbitQuality& q, Track& track) {
        q.nPositions     = track.epochs.size();
        // Epochs of the file without the satellite.
        const auto gap = [&](std::size_t from, std::size_t to, std::size_t missing) {
            if (missing > 0) q.gaps.push_back({out.epochs[from], out.epochs[to], missing});
        };
        if (track.epochs.empty()) {
            q.failure = "no positions";
            gap(0, epochs.size() - 1, epochs.size());
            return;
        }
        gap(0, track.epochs.front(), track.epochs.front());
        for (std::size_t i = 1; i < track.epochs.size(); ++i)
            gap(track.epochs[i - 1], track.epochs[i], track.epochs[i] - track.epochs[i - 1] - 1);
        gap(track.epochs.back(), epochs.size() - 1, epochs.size() - 1 - track.epochs.back());

        // Gross errors first, they would spoil the computed orbit.
        WrongValueSearch gross;
        gross.degree     = 7;
        gross.neighbours = 10;
        gross.limit      = std::max(10.0, m_wrongPositionM);
        gross.maxSpan    = 15.0 * out.intervalS;
        {
            std::vector<Eigen::Vector3d> values = track.positions;
            cleanTrack(track, values, gross, out.epochs, q.wrong);
        }

        // One orbit for every day.
        double      squares[3] = {0.0, 0.0, 0.0};
        const auto  dayOf      = [&](std::size_t i) { return std::floor(out.epochs[track.epochs[i]].sow / DAY_S + 1.0e-9); };
        std::size_t used       = 0;
        for (std::size_t first = 0; first < track.epochs.size(); first = used) {
            used = first;
            // Daily files often end with the midnight of the next day, it belongs to the last orbit.
            while (used < track.epochs.size()
                   && (dayOf(used) == dayOf(first) || (used > first && track.epochs[used] + 1 == epochs.size()
                                                       && track.times[used] - track.times[first] <= DAY_S))) ++used;
            constexpr std::size_t MIN_POSITIONS = 12;
            if (used - first < MIN_POSITIONS) continue;
            const auto slice = [&](auto& list) {
                return std::decay_t<decltype(list)>(list.begin() + static_cast<std::ptrdiff_t>(first),
                                                    list.begin() + static_cast<std::ptrdiff_t>(used));
            };
            Track                    day{slice(track.epochs), slice(track.times), slice(track.positions)};
            geodesy::OrbitFitOptions options;
            options.estimateSunlight = true;
            try {
                constexpr int MAX_ROUNDS = 4;
                for (int round = 0;; ++round) {
                    std::vector<geodesy::ObservedPosition> observed;
                    for (std::size_t i = 0; i < day.epochs.size(); ++i)
                        observed.push_back({sky(day.epochs[i]), day.positions[i], Eigen::Matrix3d::Identity()});
                    const geodesy::OrbitFit      fit = geodesy::fitOrbit(observed, options, earth);
                    std::vector<Eigen::Vector3d> left;
                    for (const auto& r : fit.residuals) left.push_back(r.difference);
                    WrongValueSearch fine;
                    fine.limit   = m_wrongPositionM;
                    fine.maxSpan = 12.0 * out.intervalS;
                    if (round < MAX_ROUNDS && cleanTrack(day, left, fine, out.epochs, q.wrong)) continue;
                    for (std::size_t i = 0; i < day.epochs.size(); ++i) {
                        const auto& r = fit.residuals[i];
                        q.points.push_back({out.epochs[day.epochs[i]], r.difference, geodesy::elementsFromState(r.orbit)});
                        for (int k = 0; k < 3; ++k) squares[k] += r.difference[k] * r.difference[k];
                    }
                    if (first == 0) q.sunlight = fit.forces.sunlight;
                    break;
                }
            } catch (const LOKIException& e) {
                q.failure = e.what();
            }
        }
        if (q.points.empty() && q.failure.empty()) q.failure = "too few positions for an orbit";
        for (int k = 0; k < 3; ++k)
            if (!q.points.empty()) q.rms[k] = std::sqrt(squares[k] / static_cast<double>(q.points.size()));
        std::sort(q.wrong.begin(), q.wrong.end(), [](const WrongPosition& a, const WrongPosition& b) {
            return a.time.totalSeconds() < b.time.totalSeconds();
        });
    };

    // Every satellite is independent, the orbits take most of the time of the program.
    std::vector<std::pair<SatelliteOrbitQuality, Track>*> list;
    for (auto& [name, entry] : satellites) list.push_back(&entry);
    std::atomic<std::size_t>        next{0};
    std::vector<std::exception_ptr> errors(std::clamp(std::thread::hardware_concurrency(), 1U, 16U));
    std::vector<std::thread>        threads;
    for (std::exception_ptr& error : errors)
        threads.emplace_back([&] {
            try {
                for (std::size_t i = next++; i < list.size(); i = next++) check(list[i]->first, list[i]->second);
            } catch (...) {
                error = std::current_exception();
            }
        });
    for (std::thread& t : threads) t.join();
    for (const std::exception_ptr& error : errors)
        if (error) std::rethrow_exception(error);
    for (auto* entry : list) out.satellites.push_back(std::move(entry->first));
    return out;
}

} // namespace loki::gnss
