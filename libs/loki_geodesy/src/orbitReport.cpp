/**
 * @file orbitReport.cpp
 * @brief Protocols and CSV files of OrbitAnalyzer.
 */
#include <loki/geodesy/orbitAnalyzer.hpp>

#include "skyProtocol.hpp"

#include <loki/core/logger.hpp>
#include <loki/geodesy/skyLoader.hpp>
#include <loki/io/csvTable.hpp>

#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>
#include <numbers>

using namespace loki;
using namespace loki::geodesyreport;
using namespace loki::geodesy::skyreport;

namespace loki::geodesy {

namespace {

constexpr double      KM = 1000.0, HOUR = 3600.0, MINUTE = 60.0, DAY = 86400.0;
constexpr double      RADIUS   = 6378137.0;     // m, equator
constexpr double      NONE     = std::numeric_limits<double>::quiet_NaN();
constexpr std::size_t MAX_ROWS = 2000;          // of a table in a protocol

std::string km(double metres, int decimals = 3)
{
    const double unit = std::pow(10.0, decimals);
    return fixed(std::round(metres / KM * unit) / unit + 0.0, decimals);      // + 0.0: no minus zero
}

std::string vectorText(const Eigen::Vector3d& v, int decimals)
{
    return fixed(v.x(), decimals) + "  " + fixed(v.y(), decimals) + "  " + fixed(v.z(), decimals);
}

double perigeeHeight(const OrbitElements& e) { return e.semiMajorAxis * (1.0 - e.eccentricity) - RADIUS; }
double apogeeHeight(const OrbitElements& e) { return e.semiMajorAxis * (1.0 + e.eccentricity) - RADIUS; }

/// Adds the columns of the elements; get gives the elements of the row.
void addElements(loki::io::CsvTable& t, std::size_t count, const std::function<OrbitElements(std::size_t)>& get,
                 const std::string& prefix = "")
{
    const auto add = [&](const std::string& name, const std::function<double(const OrbitElements&)>& value) {
        std::vector<double> column;
        for (std::size_t i = 0; i < count; ++i) column.push_back(value(get(i)));
        t.add(prefix + name, column);
    };
    add("a_km", [](const OrbitElements& e) { return e.semiMajorAxis / KM; });
    add("e", [](const OrbitElements& e) { return e.eccentricity; });
    add("inclination_deg", [](const OrbitElements& e) { return e.inclination * TO_DEG; });
    add("node_deg", [](const OrbitElements& e) { return e.node * TO_DEG; });
    add("perigee_deg", [](const OrbitElements& e) { return e.perigee * TO_DEG; });
    add("mean_anomaly_deg", [](const OrbitElements& e) { return e.meanAnomaly * TO_DEG; });
}

/// Adds position and velocity, names like x_gcrs_m and vx_gcrs_m_s.
void addState(loki::io::CsvTable& t, const std::string& frame, std::size_t count,
              const std::function<OrbitState(std::size_t)>& get)
{
    constexpr const char* AXES[] = {"x", "y", "z"};
    for (int k = 0; k < 6; ++k) {
        std::vector<double> column;
        for (std::size_t i = 0; i < count; ++i) {
            const OrbitState s = get(i);
            column.push_back(k < 3 ? s.position[k] : s.velocity[k - 3]);
        }
        t.add(k < 3 ? AXES[k] + ("_" + frame + "_m") : "v" + std::string(AXES[k - 3]) + "_" + frame + "_m_s", column);
    }
}

std::string modelText(const OrbitConfig& c)
{
    if (c.source == "tle" && c.task != "fit") return "SGP4 from two-line elements, about 1 km at the epoch and 1 - 3 km worse each day";
    std::string s = "numerical integration, ";
    s += c.forces.gravityDegree >= 2 ? "gravity field EGM2008 to the degree " + std::to_string(c.forces.gravityDegree)
                                     : std::string("the Earth as a point mass");
    if (c.forces.sun) s += ", Sun";
    if (c.forces.moon) s += ", Moon";
    if (c.forces.sunlight > 0.0 || (c.task == "fit" && c.fit.estimateSunlight)) s += ", pressure of the sunlight";
    return s;
}

void tellElements(Protocol& p, const OrbitElements& e)
{
    const double nu = convertAnomaly(e.meanAnomaly, e.eccentricity, AnomalyKind::MEAN, AnomalyKind::TRUE);
    p.fact("Semi-major axis", km(e.semiMajorAxis, 6) + " km");
    p.fact("Eccentricity", fixed(e.eccentricity, 10));
    p.fact("Inclination", degrees(e.inclination, 8) + " deg");
    p.fact("Node", degrees(e.node, 8) + " deg");
    p.fact("Argument of perigee", degrees(e.perigee, 8) + " deg");
    p.fact("Mean anomaly", degrees(e.meanAnomaly, 8) + " deg");
    p.fact("True anomaly", degrees(nu, 8) + " deg");
    p.fact("Period", fixed(orbitPeriod(e) / MINUTE, 4) + " min, " + fixed(DAY / orbitPeriod(e), 6) + " revolutions a day");
    p.fact("Height of perigee", km(perigeeHeight(e)) + " km over the equator radius");
    p.fact("Height of apogee", km(apogeeHeight(e)) + " km");
}

/// Turning of the orbit by the flattening.
void tellPrecession(Protocol& p, const OrbitElements& e)
{
    const OrbitPrecession turn = flatteningPrecession(e);
    p.fact("Node turns by", degrees(turn.nodeRate * DAY, 4) + " deg/day from the flattening of the Earth");
    p.fact("Perigee turns by", degrees(turn.perigeeRate * DAY, 4) + " deg/day");
}

std::string compass(double azimuth)
{
    constexpr const char* NAMES[] = {"N", "NE", "E", "SE", "S", "SW", "W", "NW"};
    return NAMES[static_cast<std::size_t>(std::lround(azimuth * TO_DEG / 45.0)) % 8];
}

} // namespace

// ---- task elements ---------------------------------------------------------------------

void OrbitAnalyzer::_writeElements(const std::vector<OrbitInput>& orbits) const
{
    const OrbitConfig&         c       = m_cfg.orbit;
    const std::string          dataset = _dataset();
    std::vector<OrbitElements> elements;
    std::vector<OrbitState>    fixedStates;
    for (const OrbitInput& o : orbits) {
        elements.push_back(elementsFromState(o.state));
        fixedStates.push_back(EarthOrientation(o.epoch, o.epoch).toEarth(o.epoch, o.state));
    }
    {
        Protocol p(m_cfg.protocolsDir, "orbit", dataset + "_elements", "ELEMENTS OF THE ORBITS");
        p.fact("Input", c.file + ", " + c.source);
        p.line("\n  The elements describe the ellipse that touches the orbit at the epoch (osculating elements). The axes of the");
        p.line("  inertial system GCRS are those of the year 2000; node = angle from the x axis to the point where the satellite");
        p.line("  crosses the equator to the north. ECEF is fixed to the Earth (WGS84, ITRF).");
        for (std::size_t i = 0; i < std::min(orbits.size(), MAX_ROWS); ++i) {
            const OrbitInput& o = orbits[i];
            p.line("\n" + o.name + "\n");
            p.fact("Epoch", o.epoch.text(TimeScale::UTC, 6) + " UTC, " + o.epoch.text(TimeScale::GPS, 6) + " GPS");
            tellElements(p, elements[i]);
            tellPrecession(p, elements[i]);
            p.fact("GCRS position [m]", vectorText(o.state.position, 4));
            p.fact("GCRS velocity [m/s]", vectorText(o.state.velocity, 7));
            p.fact("ECEF position [m]", vectorText(fixedStates[i].position, 4));
            p.fact("ECEF velocity [m/s]", vectorText(fixedStates[i].velocity, 7));
            if (!o.tle) continue;
            p.line("\n  Mean elements of the TLE, only for the model SGP4, in the system TEME:");
            p.fact("Catalogue number", o.tle->number);
            p.fact("Mean motion", fixed(o.tle->meanMotion, 8) + " revolutions a day");
            p.fact("Eccentricity", fixed(o.tle->eccentricity, 7));
            p.fact("Inclination", degrees(o.tle->inclination, 4) + " deg");
            p.fact("Node", degrees(o.tle->node, 4) + " deg");
            p.fact("Argument of perigee", degrees(o.tle->perigee, 4) + " deg");
            p.fact("Mean anomaly", degrees(o.tle->meanAnomaly, 4) + " deg");
            p.fact("Drag B*", scientific(o.tle->drag));
        }
        if (orbits.size() > MAX_ROWS) p.line("\n  The other orbits are in the CSV file.");
    }
    loki::io::CsvTable       t;
    std::vector<std::string> names, epochs;
    std::vector<double>      period, low, high;
    for (std::size_t i = 0; i < orbits.size(); ++i) {
        names.push_back(orbits[i].name);
        epochs.push_back(orbits[i].epoch.text(TimeScale::UTC, 6));
        period.push_back(orbitPeriod(elements[i]) / MINUTE);
        low.push_back(perigeeHeight(elements[i]) / KM);
        high.push_back(apogeeHeight(elements[i]) / KM);
    }
    t.addText("name", names);
    t.addText("epoch_utc", epochs);
    addElements(t, orbits.size(), [&](std::size_t i) { return elements[i]; });
    t.add("period_min", period);
    t.add("perigee_height_km", low);
    t.add("apogee_height_km", high);
    addState(t, "gcrs", orbits.size(), [&](std::size_t i) { return orbits[i].state; });
    addState(t, "ecef", orbits.size(), [&](std::size_t i) { return fixedStates[i]; });
    t.write(m_cfg.csvDir / ("orbit_" + dataset + "_elements.csv"));
}

// ---- task orbit ------------------------------------------------------------------------

void OrbitAnalyzer::_writeOrbit(const OrbitTrack& r) const
{
    const OrbitConfig& c       = m_cfg.orbit;
    const std::string  dataset = _dataset();
    const OrbitPoint  &first = r.points.front(), &last = r.points.back();
    const std::size_t  n = r.points.size();
    const auto         furthest = [](const std::vector<double>& d) { return *std::max_element(d.begin(), d.end()); };
    const auto         nameOf   = [](const std::string& name) -> std::string {
        if (name == "flattening") return "Flattening (J2)";
        if (name == "gravity") return "Rest of the gravity";
        if (name == "sunlight") return "Sunlight";
        return name == "sun" ? "Sun" : "Moon";
    };
    {
        Protocol p(m_cfg.protocolsDir, "orbit", dataset + "_track", "ORBIT OF A SATELLITE");
        p.fact("Satellite", r.input.name + (r.input.tle ? ", catalogue number " + r.input.tle->number : ""));
        p.fact("Input", c.file + ", " + c.source);
        p.fact("Epoch", r.input.epoch.text(TimeScale::UTC) + " UTC");
        p.fact("From, to", m_zone.text(first.time) + ", " + m_zone.text(last.time) + " (" + m_zone.name() + ")");
        p.fact("Model", modelText(c));
        if (!last.time.ut1Known()) p.fact("UT1", "the rotation of the Earth is not measured yet, the last known value is used");
        p.line("\nORBIT AT THE BEGINNING, INERTIAL SYSTEM GCRS\n");
        tellElements(p, first.elements);
        tellPrecession(p, first.elements);
        if (last.time.secondsSince(first.time) > orbitPeriod(first.elements)) {
            p.fact("Node in this orbit", degrees(r.nodeRate * DAY, 4) + " deg/day on average");
        }
        if (!r.influences.empty()) {
            p.line("\nHOW FAR THE SINGLE FORCES MOVE THE SATELLITE FROM THE ELLIPSE [km]");
            p.line("  Each force acts alone. Largest = largest distance in the interval, end = at its end.\n");
            p.head({{"force", 22}, {"largest", 14}, {"end", 12}});
            for (const ForceInfluence& f : r.influences) {
                p.row({nameOf(f.name), km(furthest(f.distance), 4), km(f.distance.back(), 4)});
            }
            std::vector<double> all;
            for (const OrbitPoint& x : r.points) all.push_back(x.departure.norm());
            p.row({"This orbit", km(furthest(all), 4), km(all.back(), 4)});
        }
        p.line("\nPOSITIONS");
        p.line("  Under the satellite: geodetic latitude and longitude. Light: - = in the shadow of the Earth. From the ellipse:");
        p.line("  up, along the flight and across it, from the ellipse of the first line.\n");
        p.head({{"local time", 20}, {"lat [deg]", 10}, {"lon [deg]", 10}, {"height [km]", 12}, {"light", 6},
                {"X ECEF [km]", 13}, {"Y ECEF [km]", 13}, {"Z ECEF [km]", 13}, {"up, along, across [km]", 20}});
        for (std::size_t i = 0; i < std::min(n, MAX_ROWS); ++i) {
            const OrbitPoint& x = r.points[i];
            p.row({m_zone.text(x.time), fixed(x.latitude, 4), fixed(x.longitude, 4), km(x.height), x.sunlit ? "sun" : "-",
                   km(x.fixed.position.x()), km(x.fixed.position.y()), km(x.fixed.position.z()),
                   km(x.departure.x(), 2) + "  " + km(x.departure.y(), 2) + "  " + km(x.departure.z(), 2)});
        }
        if (n > MAX_ROWS) p.line("\n  The other positions are in the CSV file.");
        if (!r.input.tle) {
            p.line("\n  Not included: drag of the air (km a day under 500 km), tides and relativity (metres). The pressure of the");
            p.line("  sunlight moves navigation satellites by tens of metres a day, it is set by orbit.forces.sunlight_m2_kg.");
        }
    }

    loki::io::CsvTable       t;
    std::vector<std::string> utc, local;
    for (const OrbitPoint& x : r.points) {
        utc.push_back(x.time.text(TimeScale::UTC, 3));
        local.push_back(m_zone.text(x.time, 3));
    }
    t.addText("utc", utc);
    t.addText("local", local);
    const auto numbers = [&](const std::string& name, const std::function<double(const OrbitPoint&)>& value) {
        std::vector<double> column;
        for (const OrbitPoint& x : r.points) column.push_back(value(x));
        t.add(name, column);
    };
    numbers("mjd_local", [&](const OrbitPoint& x) { return mjdUtc(x.time) + m_zone.offset(x.time) / DAY; });
    numbers("hours", [&](const OrbitPoint& x) { return x.time.secondsSince(first.time) / HOUR; });
    numbers("latitude_deg", [](const OrbitPoint& x) { return x.latitude; });
    numbers("longitude_deg", [](const OrbitPoint& x) { return x.longitude; });
    numbers("height_km", [](const OrbitPoint& x) { return x.height / KM; });
    numbers("sunlit", [](const OrbitPoint& x) { return x.sunlit ? 1.0 : 0.0; });
    addState(t, "gcrs", n, [&](std::size_t i) { return r.points[i].inertial; });
    addState(t, "ecef", n, [&](std::size_t i) { return r.points[i].fixed; });
    addElements(t, n, [&](std::size_t i) { return r.points[i].elements; });
    numbers("up_km", [](const OrbitPoint& x) { return x.departure.x() / KM; });
    numbers("along_km", [](const OrbitPoint& x) { return x.departure.y() / KM; });
    numbers("across_km", [](const OrbitPoint& x) { return x.departure.z() / KM; });
    for (const ForceInfluence& f : r.influences) {
        std::vector<double> column;
        for (const double d : f.distance) column.push_back(d / KM);
        t.add(f.name + "_km", column);
    }
    t.addText("satellite", {r.input.name});
    t.addText("model", {r.input.tle ? "SGP4" : "numerical integration"});
    t.addText("time_zone", {m_zone.name()});
    t.write(m_cfg.csvDir / ("orbit_" + dataset + "_track.csv"));
}

// ---- task lagrange ---------------------------------------------------------------------

void OrbitAnalyzer::_writeLagrange(const MeanElementsTrack& r) const
{
    const OrbitConfig&       c       = m_cfg.orbit;
    const std::string        dataset = _dataset();
    const std::size_t        n       = r.points.size();
    const MeanElementsPoint &first = r.points.front(), &last = r.points.back();
    const double             days   = last.time.secondsSince(first.time) / DAY;
    const auto               nameOf = [](const std::string& name) -> std::string {
        if (name == "flattening") return "Flattening (J2)";
        if (name == "zonal") return "Other zonal terms";
        if (name == "resonance") return "Resonance with the Earth";
        if (name == "sunlight") return "Sunlight";
        return name == "sun" ? "Sun" : "Moon";
    };
    const auto rounded = [](double value, int decimals) {
        const double unit = std::pow(10.0, decimals);
        return fixed(std::round(value * unit) / unit + 0.0, decimals);      // + 0.0: no minus zero
    };
    const auto signedDegrees = [&](double angle, int decimals) { return rounded(angle * TO_DEG, decimals); };
    {
        Protocol p(m_cfg.protocolsDir, "orbit", dataset + "_lagrange", "MEAN ELEMENTS BY THE EQUATIONS OF LAGRANGE");
        p.fact("Satellite", r.input.name + (r.input.tle ? ", catalogue number " + r.input.tle->number : ""));
        p.fact("Input", c.file + ", " + c.source);
        p.fact("From, to", m_zone.text(first.time) + ", " + m_zone.text(last.time) + " (" + m_zone.name() + ")");
        std::string forces;
        for (const ForceRates& f : r.forces) forces += (forces.empty() ? "" : ", ") + nameOf(f.name);
        p.fact("Forces", forces.empty() ? "none" : forces);
        if (c.forces.gravityDegree >= 2) p.fact("Gravity field", "EGM2008 to the degree " + std::to_string(c.forces.gravityDegree));
        p.line("\n  The elements of the ellipse that touches the orbit swing during every revolution. Mean elements are without");
        p.line("  these swings. The equations of Lagrange give their slow changes directly from the potential of the forces.");

        p.line("\nMEAN ELEMENTS, INERTIAL SYSTEM GCRS\n");
        p.head({{"element", 24}, {"beginning", 18}, {"end", 18}, {"change", 16}});
        const OrbitElements &a = first.mean, &b = last.mean;
        p.row({"Semi-major axis [km]", km(a.semiMajorAxis, 4), km(b.semiMajorAxis, 4), km(b.semiMajorAxis - a.semiMajorAxis, 4)});
        p.row({"Eccentricity", fixed(a.eccentricity, 8), fixed(b.eccentricity, 8), fixed(b.eccentricity - a.eccentricity, 8)});
        const auto angle = [&](const std::string& name, double from, double to, double change) {
            p.row({name, degrees(from, 5), degrees(to, 5), signedDegrees(change, 5)});
        };
        angle("Inclination [deg]", a.inclination, b.inclination, b.inclination - a.inclination);
        // The rate says how many whole turns are in the change.
        const auto turned = [&](double from, double to, double rate) {
            constexpr double TURN = 2.0 * std::numbers::pi;
            return to - from + TURN * std::round((rate * days * DAY - (to - from)) / TURN);
        };
        angle("Node [deg]", a.node, b.node, turned(a.node, b.node, r.total.node));
        angle("Arg. of perigee [deg]", a.perigee, b.perigee, turned(a.perigee, b.perigee, r.total.perigee));

        p.line("\nWHAT THE FORCES CAUSE, MEAN RATES FOR A DAY\n");
        p.head({{"force", 26}, {"a [m]", 11}, {"e [1e-6]", 11}, {"inclin. [deg]", 15}, {"node [deg]", 13}, {"perigee [deg]", 15}});
        const auto rates = [&](const std::string& name, const ElementRates& v) {
            p.row({name, rounded(v.semiMajorAxis * DAY, 2), rounded(v.eccentricity * DAY * 1.0e6, 3), signedDegrees(v.inclination * DAY, 6),
                   signedDegrees(v.node * DAY, 6), signedDegrees(v.perigee * DAY, 6)});
        };
        for (const ForceRates& f : r.forces) rates(nameOf(f.name), f.rates);
        rates("Together", r.total);
        if (r.resonance) {
            p.line("\n  Resonance: " + std::to_string(r.resonance->revolutions) + " revolutions take the same time as "
                   + std::to_string(r.resonance->days) + (r.resonance->days == 1 ? " turn" : " turns")
                   + " of the Earth. The same bumps of the gravity field");
            p.line("  push the satellite at the same places again and again and slowly change the semi-major axis.");
        }

        p.line("\nSPECIAL ORBITS\n");
        p.fact("Sun-synchronous", "the node must turn by " + degrees(SUN_SYNCHRONOUS_RATE * DAY, 4) + " deg/day, here it turns by "
                                      + signedDegrees(r.total.node * DAY, 4));
        p.fact("  inclination for it", r.sunSynchronous ? degrees(*r.sunSynchronous, 3) + " deg for this size and shape"
                                                        : std::string("none, the orbit is too high"));
        p.fact("Critical inclination", degrees(criticalInclination(), 3) + " and " + degrees(std::numbers::pi - criticalInclination(), 3)
                                           + " deg, there the flattening does not turn the perigee");
        const TrackRepetition& t = r.track;
        p.fact("Repeating track", std::to_string(t.cycle.revolutions) + " revolutions in " + fixed(t.period / DAY, 4) + " days ("
                                      + std::to_string(t.cycle.days) + (t.cycle.days == 1 ? " turn" : " turns") + " of the Earth under the orbit)");
        p.fact("  shift of the track", fixed(std::abs(t.shift) / KM, 2) + " km to the " + (t.shift < 0.0 ? "west" : "east")
                                           + " on the equator after this time");
        p.fact("  exact repetition", "with the semi-major axis changed by " + fixed(t.correction, 1) + " m");
        p.fact("Node to node", fixed(t.revolution / MINUTE, 4) + " min, Kepler " + fixed(orbitPeriod(a) / MINUTE, 4) + " min");

        if (r.compared) {
            p.line("\nCOMPARISON WITH THE NUMERICAL ORBIT WITH THE SAME FORCES\n");
            p.head({{"", 30}, {"RMS [m]", 12}, {"largest [m]", 13}, {"end [m]", 12}});
            const auto compare = [&](const std::string& name, const std::function<double(const MeanElementsPoint&)>& value) {
                double sum = 0.0, largest = 0.0;
                for (const MeanElementsPoint& x : r.points) {
                    sum += value(x) * value(x);
                    largest = std::max(largest, std::abs(value(x)));
                }
                p.row({name, fixed(std::sqrt(sum / static_cast<double>(n)), 1), fixed(largest, 1), fixed(value(last), 1)});
            };
            compare("Semi-major axis", [](const MeanElementsPoint& x) { return x.axis; });
            compare("Shape (e, perigee)", [](const MeanElementsPoint& x) { return x.shape; });
            compare("Plane (inclination, node)", [](const MeanElementsPoint& x) { return x.plane; });
            p.line("\n  Shape = shift of the centre of the ellipse, plane = largest distance of the two planes on the orbit. The periodic");
            p.line("  changes of the first order are removed from the numerical orbit, those of the second order stay in the difference.");
        }
        p.line("\nMEAN ELEMENTS IN TIME\n");
        p.head({{"local time", 20}, {"a [km]", 13}, {"e", 11}, {"inclin. [deg]", 14}, {"node [deg]", 12}, {"perigee [deg]", 14}});
        for (std::size_t i = 0; i < std::min(n, MAX_ROWS); ++i) {
            const OrbitElements& e = r.points[i].mean;
            p.row({m_zone.text(r.points[i].time), km(e.semiMajorAxis, 4), fixed(e.eccentricity, 8), degrees(e.inclination, 5),
                   degrees(e.node, 4), degrees(e.perigee, 4)});
        }
        if (n > MAX_ROWS) p.line("\n  The other times are in the CSV file.");
    }

    loki::io::CsvTable       t;
    std::vector<std::string> utc, local, names;
    for (const MeanElementsPoint& x : r.points) {
        utc.push_back(x.time.text(TimeScale::UTC, 3));
        local.push_back(m_zone.text(x.time, 3));
    }
    t.addText("utc", utc);
    t.addText("local", local);
    const auto numbers = [&](const std::string& name, const std::function<double(const MeanElementsPoint&)>& value) {
        std::vector<double> column;
        for (const MeanElementsPoint& x : r.points) column.push_back(value(x));
        t.add(name, column);
    };
    numbers("mjd_local", [&](const MeanElementsPoint& x) { return mjdUtc(x.time) + m_zone.offset(x.time) / DAY; });
    numbers("days", [&](const MeanElementsPoint& x) { return x.time.secondsSince(first.time) / DAY; });
    addElements(t, n, [&](std::size_t i) { return r.points[i].mean; });
    if (r.compared) {
        addElements(t, n, [&](std::size_t i) { return r.points[i].osculating; }, "osculating_");
        addElements(t, n, [&](std::size_t i) { return r.points[i].numericalMean; }, "numerical_");
        numbers("axis_difference_m", [](const MeanElementsPoint& x) { return x.axis; });
        numbers("shape_difference_m", [](const MeanElementsPoint& x) { return x.shape; });
        numbers("plane_difference_m", [](const MeanElementsPoint& x) { return x.plane; });
    }
    const auto byForce = [&](const std::string& name, const std::function<double(const ElementRates&)>& value) {
        std::vector<double> column;
        for (const ForceRates& f : r.forces) column.push_back(value(f.rates) * DAY);
        t.add(name, column);
    };
    for (const ForceRates& f : r.forces) names.push_back(f.name);
    t.addText("force", names);
    byForce("force_a_m_day", [](const ElementRates& v) { return v.semiMajorAxis; });
    byForce("force_e_day", [](const ElementRates& v) { return v.eccentricity; });
    byForce("force_inclination_deg_day", [](const ElementRates& v) { return v.inclination * TO_DEG; });
    byForce("force_node_deg_day", [](const ElementRates& v) { return v.node * TO_DEG; });
    byForce("force_perigee_deg_day", [](const ElementRates& v) { return v.perigee * TO_DEG; });
    t.add("sun_synchronous_deg", std::vector<double>{r.sunSynchronous ? *r.sunSynchronous * TO_DEG : NONE});
    t.add("track_revolutions", std::vector<double>{static_cast<double>(r.track.cycle.revolutions)});
    t.add("track_days", std::vector<double>{static_cast<double>(r.track.cycle.days)});
    t.add("track_shift_km", std::vector<double>{r.track.shift / KM});
    t.addText("satellite", {r.input.name});
    t.addText("time_zone", {m_zone.name()});
    t.write(m_cfg.csvDir / ("orbit_" + dataset + "_lagrange.csv"));
}

// ---- task fit --------------------------------------------------------------------------

void OrbitAnalyzer::_writeFit(const DeterminedOrbit& r) const
{
    const OrbitConfig&                c       = m_cfg.orbit;
    const std::string                 dataset = _dataset();
    const OrbitFit&                   f       = r.fit;
    const std::vector<OrbitResidual>& x       = f.residuals;
    const std::size_t                 n       = x.size();
    const OrbitElements               e       = elementsFromState(f.state);
    const OrbitElements               accuracy = elementsAccuracy(f.state, f.covariance);
    const bool                        sunlight = f.covariance.rows() > 6;
    const double                      lightSigma = sunlight ? std::sqrt(f.covariance(6, 6)) : 0.0;
    const auto left = std::count_if(x.begin(), x.end(), [](const OrbitResidual& v) { return !v.used; });
    const auto odd  = std::count_if(x.begin(), x.end(), [](const OrbitResidual& v) { return v.suspicious; });
    const auto nameOf = [](const std::string& name) -> std::string {
        if (name == "ellipse") return "Ellipse of Kepler";
        if (name == "flattening") return "+ flattening (J2)";
        if (name == "gravity") return "+ rest of the gravity";
        if (name == "moon") return "+ Moon";
        return name == "sun" ? "+ Sun" : "+ sunlight";
    };
    const auto sigma = [&f](Eigen::Index i) { return std::sqrt(f.covariance(i, i)); };
    {
        Protocol p(m_cfg.protocolsDir, "orbit", dataset + "_fit", "ORBIT FROM POSITIONS");
        p.fact("Satellite", r.input.name);
        p.fact("Input", c.file + ", " + (c.frame == "ecef" ? "ECEF" : "GCRS"));
        p.fact("From, to", m_zone.text(x.front().time) + ", " + m_zone.text(x.back().time) + " (" + m_zone.name() + ")");
        p.fact("Model", modelText(c));
        p.fact("Positions", std::to_string(n) + ", left out " + std::to_string(left) + ", suspicious " + std::to_string(odd));
        p.fact("Accuracy of input", r.input.knownAccuracy ? "from the file" : "not given, all positions have the same weight");
        p.fact("Redundancy", std::to_string(f.dof));
        if (r.input.knownAccuracy) {
            p.fact("Sigma0", fixed(f.sigma0, 4) + " (1 = the positions fit as well as their accuracy says), p-value "
                                 + fixed(f.globalPValue, 4));
        } else {
            p.fact("Accuracy of one axis", fixed(f.sigma0, 4) + " m, from the residuals");
        }
        p.fact("Distance (RMS)", fixed(f.rms, 4) + " m between the positions and the orbit");
        const bool measured = c.fit.variance == "a_posteriori" || !r.input.knownAccuracy;
        p.fact("Accuracy below", measured ? "from the residuals (a posteriori)" : "from the accuracy in the file (a priori)");
        p.line("  The accuracy counts with random errors. Forces that are not in the model shift the orbit more.");

        p.line("\nORBIT AT THE FIRST POSITION, INERTIAL SYSTEM GCRS\n");
        p.fact("Epoch", f.epoch.text(TimeScale::UTC, 6) + " UTC, " + f.epoch.text(TimeScale::GPS, 6) + " GPS");
        p.line();
        p.head({{"element", 24}, {"value", 20}, {"std. deviation", 18}});
        p.row({"Semi-major axis [km]", km(e.semiMajorAxis, 6), km(accuracy.semiMajorAxis, 6)});
        p.row({"Eccentricity", fixed(e.eccentricity, 10), fixed(accuracy.eccentricity, 10)});
        p.row({"Inclination [deg]", degrees(e.inclination, 8), degrees(accuracy.inclination, 8)});
        p.row({"Node [deg]", degrees(e.node, 8), degrees(accuracy.node, 8)});
        p.row({"Arg. of perigee [deg]", degrees(e.perigee, 8), degrees(accuracy.perigee, 8)});
        p.row({"Mean anomaly [deg]", degrees(e.meanAnomaly, 8), degrees(accuracy.meanAnomaly, 8)});
        constexpr const char* AXES[] = {"X", "Y", "Z"};
        for (int k = 0; k < 3; ++k) p.row({AXES[k] + std::string(" [m]"), fixed(f.state.position[k], 4), fixed(sigma(k), 4)});
        for (int k = 0; k < 3; ++k) {
            p.row({"V" + std::string(AXES[k]) + " [m/s]", fixed(f.state.velocity[k], 7), fixed(sigma(k + 3), 7)});
        }
        if (sunlight) {
            p.row({"Sunlight [m^2/kg]", fixed(f.forces.sunlight, 6), fixed(lightSigma, 6)});
            p.line("\n  Sunlight = coefficient of the surface (1 = black, 2 = mirror) * area / mass.");
            constexpr double CLEAR = 3.0;
            if (std::abs(f.forces.sunlight) < CLEAR * lightSigma) {
                p.line("  It cannot be told from zero here, the positions are too short or not accurate enough.");
            } else if (f.forces.sunlight < 0.0) {
                p.line("  A negative value is not possible, it replaces another force that is not in the model.");
            }
        }
        p.line("\n  To compute this orbit to other times: orbit.source \"state\", frame \"gcrs\", epoch_scale \"utc\", the same forces,");
        p.line("  sunlight_m2_kg " + fixed(f.forces.sunlight, 6) + ", and a file with the line");
        std::string line = r.input.name + c.delimiter + f.epoch.text(TimeScale::UTC, 9);
        for (int k = 0; k < 3; ++k) line += c.delimiter + fixed(f.state.position[k], 4);
        for (int k = 0; k < 3; ++k) line += c.delimiter + fixed(f.state.velocity[k], 8);
        p.line("  " + line);

        p.line("\nHOW WELL SIMPLER MODELS FIT THE SAME POSITIONS");
        p.line("  Each line adds one force and the orbit is determined again.\n");
        p.head({{"model", 24}, {"RMS distance [m]", 18}, {"largest [m]", 14}});
        for (const ModelFit& m : r.models) {
            double largest = 0.0;
            for (const double d : m.distance) largest = std::fmax(largest, d);
            p.row({nameOf(m.name), fixed(m.rms, 4), std::isnan(m.rms) ? "-" : fixed(largest, 4)});
        }

        p.line("\nPOSITIONS");
        p.line("  Measured minus determined: up, along the flight, across it. Std. dev. = accuracy of the determined position.\n");
        p.head({{"local time", 24}, {"up [m]", 14}, {"along [m]", 14}, {"across [m]", 14}, {"distance [m]", 14},
                {"std. dev. [m]", 14}, {"p-value", 10}, {"note", 12}});
        for (std::size_t i = 0; i < std::min(n, MAX_ROWS); ++i) {
            const OrbitResidual& v = x[i];
            p.row({m_zone.text(v.time, 3), fixed(v.difference.x(), 4), fixed(v.difference.y(), 4), fixed(v.difference.z(), 4),
                   fixed(v.difference.norm(), 4), fixed(v.sigma, 4), v.used ? fixed(v.pValue, 4) : "-",
                   !v.used ? "left out" : v.suspicious ? "SUSPICIOUS" : std::isnan(v.pValue) ? "cannot be tested" : "ok"});
        }
        if (n > MAX_ROWS) p.line("\n  The other positions are in the CSV file.");
    }

    loki::io::CsvTable       t;
    std::vector<std::string> utc, local;
    for (const OrbitResidual& v : x) {
        utc.push_back(v.time.text(TimeScale::UTC, 3));
        local.push_back(m_zone.text(v.time, 3));
    }
    t.addText("utc", utc);
    t.addText("local", local);
    const auto numbers = [&](const std::string& name, const std::function<double(const OrbitResidual&)>& value) {
        std::vector<double> column;
        for (const OrbitResidual& v : x) column.push_back(value(v));
        t.add(name, column);
    };
    numbers("mjd_local", [&](const OrbitResidual& v) { return mjdUtc(v.time) + m_zone.offset(v.time) / DAY; });
    numbers("hours", [&](const OrbitResidual& v) { return v.time.secondsSince(x.front().time) / HOUR; });
    numbers("up_m", [](const OrbitResidual& v) { return v.difference.x(); });
    numbers("along_m", [](const OrbitResidual& v) { return v.difference.y(); });
    numbers("across_m", [](const OrbitResidual& v) { return v.difference.z(); });
    numbers("sigma_m", [](const OrbitResidual& v) { return v.sigma; });
    numbers("used", [](const OrbitResidual& v) { return v.used ? 1.0 : 0.0; });
    numbers("suspicious", [](const OrbitResidual& v) { return v.suspicious ? 1.0 : 0.0; });
    numbers("p_value", [](const OrbitResidual& v) { return v.used ? v.pValue : NONE; });
    addState(t, "gcrs", n, [&](std::size_t i) { return x[i].orbit; });
    addState(t, "ecef", n, [&](std::size_t i) { return r.input.earth->toEarth(x[i].time, x[i].orbit); });
    std::vector<std::string> models;
    std::vector<double>      rms;
    for (const ModelFit& m : r.models) {
        t.add(m.name + "_m", m.distance);
        models.push_back(m.name);
        rms.push_back(m.rms);
    }
    t.addText("model", models);
    t.add("model_rms_m", rms);
    std::vector<std::string> names{"a_km", "e", "inclination_deg", "node_deg", "perigee_deg", "mean_anomaly_deg",
                                   "x_m", "y_m", "z_m", "vx_m_s", "vy_m_s", "vz_m_s"};
    std::vector<double> values, sigmas;
    for (const OrbitElements* o : {&e, &accuracy}) {
        std::vector<double>& to = o == &e ? values : sigmas;
        to = {o->semiMajorAxis / KM, o->eccentricity, o->inclination * TO_DEG, o->node * TO_DEG, o->perigee * TO_DEG,
              o->meanAnomaly * TO_DEG};
    }
    for (int k = 0; k < 6; ++k) {
        values.push_back(k < 3 ? f.state.position[k] : f.state.velocity[k - 3]);
        sigmas.push_back(sigma(k));
    }
    if (sunlight) {
        names.emplace_back("sunlight_m2_kg");
        values.push_back(f.forces.sunlight);
        sigmas.push_back(lightSigma);
    }
    t.addText("parameter", names);
    t.add("value", values);
    t.add("std_deviation", sigmas);
    t.addText("satellite", {r.input.name});
    t.addText("time_zone", {m_zone.name()});
    t.write(m_cfg.csvDir / ("orbit_" + dataset + "_fit.csv"));
}

// ---- task passes -----------------------------------------------------------------------

void OrbitAnalyzer::_writePasses(const std::vector<SatellitePasses>& r) const
{
    struct Row {
        const OrbitInput*    orbit;
        const SatellitePass* pass;
    };
    std::vector<Row> rows;
    for (const SatellitePasses& s : r) {
        for (const SatellitePass& x : s.passes) rows.push_back({&s.input, &x});
    }
    std::sort(rows.begin(), rows.end(),
              [](const Row& a, const Row& b) { return b.pass->rise.time.secondsSince(a.pass->rise.time) > 0.0; });
    const OrbitConfig& c       = m_cfg.orbit;
    const std::string  dataset = _dataset();
    const auto clock = [&](const SkyTime& t) {
        const std::string text = m_zone.text(t);
        return text.substr(text.find(' ') + 1);
    };
    const auto seen = std::count_if(rows.begin(), rows.end(), [](const Row& x) { return x.pass->visibleFrom.has_value(); });
    {
        Protocol p(m_cfg.protocolsDir, "orbit", dataset + "_passes", "PASSES OVER A PLACE");
        p.fact("Place", siteText(c.site));
        p.fact("Input", c.file + ", " + c.source);
        p.fact("Satellites", std::to_string(r.size()));
        p.fact("From", (c.interval.start.empty() ? std::string("the epoch of each satellite") : c.interval.start) + ", "
                           + fixed(c.interval.hours, 1) + " h");
        p.fact("Local time", m_zone.name());
        p.fact("Lowest elevation", fixed(c.minElevationDeg, 1) + " deg");
        p.fact("Model", modelText(c));
        p.fact("Passes", std::to_string(rows.size()) + ", visible by eye " + std::to_string(seen));
        p.line("\n  Rise and set = the satellite crosses the lowest elevation, < or > = it was or stays over it. Top = the highest");
        p.line("  point. Visible by eye: the satellite is in the sunlight and the Sun is more than 6 deg under the horizon; only");
        p.line("  large satellites are bright enough. Azimuth from the north clockwise. One km along the orbit is about 0.1 s.\n");
        p.head({{"satellite", 22}, {"date", 11}, {"rise", 10}, {"az. [deg]", 10}, {"top", 9}, {"elev. [deg]", 12},
                {"az. [deg]", 10}, {"dist. [km]", 11}, {"set", 10}, {"az. [deg]", 10}, {"visible by eye", 20}});
        constexpr std::size_t NAME = 22;
        for (std::size_t i = 0; i < std::min(rows.size(), MAX_ROWS); ++i) {
            const SatellitePass& x = *rows[i].pass;
            const auto           direction = [](double az) { return degrees(az, 0) + " " + compass(az); };
            p.row({rows[i].orbit->name.substr(0, NAME), m_zone.text(x.rise.time).substr(0, 10),
                   (x.risesInside ? "" : "<") + clock(x.rise.time), direction(x.rise.azimuth), clock(x.top.time),
                   degrees(x.top.elevation, 1), direction(x.top.azimuth), km(x.top.distance, 0),
                   (x.setsInside ? "" : ">") + clock(x.set.time), direction(x.set.azimuth),
                   x.visibleFrom ? clock(*x.visibleFrom) + " - " + clock(*x.visibleTo) : "-"});
        }
        if (rows.size() > MAX_ROWS) p.line("\n  The other passes are in the CSV file.");
        if (rows.empty()) p.line("  No pass in the interval.");
    }

    loki::io::CsvTable t;
    const auto texts = [&](const std::string& name, const std::function<std::string(const Row&)>& value) {
        std::vector<std::string> column;
        for (const Row& x : rows) column.push_back(value(x));
        t.addText(name, column);
    };
    const auto numbers = [&](const std::string& name, const std::function<double(const SatellitePass&)>& value) {
        std::vector<double> column;
        for (const Row& x : rows) column.push_back(value(*x.pass));
        t.add(name, column);
    };
    const auto mjdLocal = [&](const SkyTime& time) { return mjdUtc(time) + m_zone.offset(time) / DAY; };
    texts("satellite", [](const Row& x) { return x.orbit->name; });
    texts("rise_local", [&](const Row& x) { return m_zone.text(x.pass->rise.time, 1); });
    texts("top_local", [&](const Row& x) { return m_zone.text(x.pass->top.time, 1); });
    texts("set_local", [&](const Row& x) { return m_zone.text(x.pass->set.time, 1); });
    texts("visible_from", [&](const Row& x) { return x.pass->visibleFrom ? m_zone.text(*x.pass->visibleFrom, 1) : ""; });
    texts("visible_to", [&](const Row& x) { return x.pass->visibleTo ? m_zone.text(*x.pass->visibleTo, 1) : ""; });
    numbers("rise_mjd", [&](const SatellitePass& x) { return mjdLocal(x.rise.time); });
    numbers("top_mjd", [&](const SatellitePass& x) { return mjdLocal(x.top.time); });
    numbers("set_mjd", [&](const SatellitePass& x) { return mjdLocal(x.set.time); });
    numbers("visible_from_mjd", [&](const SatellitePass& x) { return x.visibleFrom ? mjdLocal(*x.visibleFrom) : NONE; });
    numbers("visible_to_mjd", [&](const SatellitePass& x) { return x.visibleTo ? mjdLocal(*x.visibleTo) : NONE; });
    numbers("rise_azimuth_deg", [](const SatellitePass& x) { return x.rise.azimuth * TO_DEG; });
    numbers("top_azimuth_deg", [](const SatellitePass& x) { return x.top.azimuth * TO_DEG; });
    numbers("top_elevation_deg", [](const SatellitePass& x) { return x.top.elevation * TO_DEG; });
    numbers("top_distance_km", [](const SatellitePass& x) { return x.top.distance / KM; });
    numbers("set_azimuth_deg", [](const SatellitePass& x) { return x.set.azimuth * TO_DEG; });
    numbers("complete", [](const SatellitePass& x) { return x.risesInside && x.setsInside ? 1.0 : 0.0; });
    t.add("min_elevation_deg", c.minElevationDeg);
    t.addText("site", {c.site.name});
    t.addText("time_zone", {m_zone.name()});
    t.write(m_cfg.csvDir / ("orbit_" + dataset + "_passes.csv"));

    loki::io::CsvTable  sky;
    std::vector<double> number, mjd, azimuth, elevation, distance, visible;
    for (std::size_t i = 0; i < rows.size(); ++i) {
        for (const SatelliteInSky& x : rows[i].pass->track) {
            number.push_back(static_cast<double>(i + 1));
            mjd.push_back(mjdLocal(x.time));
            azimuth.push_back(x.azimuth * TO_DEG);
            elevation.push_back(x.elevation * TO_DEG);
            distance.push_back(x.distance / KM);
            visible.push_back(x.visible() ? 1.0 : 0.0);
        }
    }
    sky.add("pass", number);
    sky.add("mjd_local", mjd);
    sky.add("azimuth_deg", azimuth);
    sky.add("elevation_deg", elevation);
    sky.add("distance_km", distance);
    sky.add("visible", visible);
    std::vector<std::string> names;
    for (const Row& x : rows) names.push_back(x.orbit->name + ", " + m_zone.text(x.pass->top.time).substr(5, 11));
    sky.addText("pass_name", names);
    sky.addText("site", {c.site.name});
    sky.write(m_cfg.csvDir / ("orbit_" + dataset + "_sky.csv"));
}

} // namespace loki::geodesy
