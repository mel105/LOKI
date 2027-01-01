#include <loki/geodesy/orbitLoader.hpp>

#include "textTable.hpp"

#include <loki/core/exceptions.hpp>
#include <loki/core/logger.hpp>
#include <loki/geodesy/satelliteOrbit.hpp>
#include <loki/geodesy/skyLoader.hpp>

#include <algorithm>
#include <array>
#include <memory>
#include <numbers>

using namespace loki;

namespace loki::geodesy {

namespace {

constexpr std::size_t CELLS = 8, VALUES = 6;

OrbitInput fromTle(const TwoLineElements& t)
{
    const auto earth = std::make_shared<const EarthOrientation>(t.epoch, t.epoch);
    return {t.name, t.epoch, TleOrbit(t, earth).at(t.epoch), t};
}

/// The six numbers of a line as the position and velocity in GCRS.
OrbitState stateOf(const OrbitConfig& c, const SkyTime& epoch, const std::array<double, VALUES>& v)
{
    constexpr double TO_RAD = std::numbers::pi / 180.0, KM = 1000.0;
    if (c.source == "elements") {
        OrbitElements el;
        el.semiMajorAxis = v[0] * KM;
        el.eccentricity  = v[1];
        el.inclination   = v[2] * TO_RAD;
        el.node          = v[3] * TO_RAD;
        el.perigee       = v[4] * TO_RAD;
        el.meanAnomaly   = convertAnomaly(v[5] * TO_RAD, v[1], anomalyFromString(c.anomaly), AnomalyKind::MEAN);
        if (!(v[2] >= 0.0 && v[2] <= 180.0)) throw DataException("The inclination must be 0 - 180 deg.");
        return stateFromElements(el);
    }
    const OrbitState s{{v[0], v[1], v[2]}, {v[3], v[4], v[5]}};
    return c.frame == "ecef" ? EarthOrientation(epoch, epoch).toInertial(epoch, s) : s;
}

} // namespace

std::vector<OrbitInput> loadOrbits(const OrbitAppConfig& cfg)
{
    const OrbitConfig&          c    = cfg.orbit;
    const std::filesystem::path path = cfg.workspace / "INPUT" / c.file;
    const auto                  mine = [&c](const std::string& name) { return c.satellite.empty() || name == c.satellite; };
    std::vector<OrbitInput>     out;
    std::size_t                 all = 0;
    bool                        failed = false;
    if (c.source == "tle") {
        for (const TwoLineElements& t : loadTles(path)) {
            ++all;
            if (!mine(t.name) && !mine(t.number)) continue;
            try {
                out.push_back(fromTle(t));
            } catch (const DataException& e) {      // others in the file can be good
                LOKI_WARNING("OrbitLoader: " + t.name + " is left out. " + e.what());
                failed = true;
            }
        }
    } else {
        const TimeZone zone(c.timeZone);
        readLines(path, c.delimiter[0], CELLS, [&](const Cells& cells) {
            ++all;
            if (!cells.has(0)) throw ParseException(cells.where + ": the name is missing.");
            if (!mine(cells.text[0])) return;
            const CalendarTime         clock = parseCalendar(cells.has(1) ? cells.text[1] : "", cells.where);
            std::array<double, VALUES> v{};
            for (std::size_t i = 0; i < VALUES; ++i) v[i] = cells.number(i + 2, "number " + std::to_string(i + 1));
            try {
                OrbitInput o;
                o.name  = cells.text[0];
                o.epoch = c.epochScale == "local" ? zone.toTime(clock)
                                                  : SkyTime(clock, timeScaleFromString(c.epochScale));
                o.state = stateOf(c, o.epoch, v);
                static_cast<void>(elementsFromState(o.state));      // throws if it is not an orbit
                out.push_back(o);
            } catch (const DataException& e) {
                throw ParseException(cells.where + ": " + e.what());
            }
        });
    }
    if (out.empty() && failed) throw DataException("SGP4 cannot use the elements in " + c.file + ".");
    if (out.empty()) {
        throw DataException(all == 0 ? "No orbit in " + c.file + "."
                                     : "Satellite '" + c.satellite + "' is not in " + c.file + ".");
    }
    LOKI_INFO("OrbitLoader: " + std::to_string(out.size()) + " of " + std::to_string(all) + " orbits");
    return out;
}

} // namespace loki::geodesy
