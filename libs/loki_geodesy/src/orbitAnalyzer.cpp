#include <loki/geodesy/orbitAnalyzer.hpp>

#include <loki/core/exceptions.hpp>
#include <loki/core/logger.hpp>
#include <loki/geodesy/coordTransform.hpp>
#include <loki/geodesy/skyLoader.hpp>

#include <cctype>
#include <cmath>
#include <filesystem>
#include <limits>
#include <memory>
#include <numbers>

using namespace loki;

namespace loki::geodesy {

namespace {

constexpr double HOUR = 3600.0, MINUTE = 60.0, DAY = 86400.0;
constexpr double TO_RAD = std::numbers::pi / 180.0;

OrbitForces forcesOf(const OrbitForcesConfig& c) { return {c.gravityDegree, true, true, c.sun, c.moon, c.sunlight}; }

/// Orbit of the input in an interval and the orientation of the Earth for it.
struct PreparedOrbit {
    std::shared_ptr<const EarthOrientation> earth;
    std::unique_ptr<const SatelliteOrbit>   orbit;
};

PreparedOrbit prepared(const OrbitInput& in, const OrbitForces& forces, const SkyTime& first, const SkyTime& last)
{
    PreparedOrbit p;
    if (in.tle) {
        constexpr double OLD_DAYS = 14.0;
        const double     days     = std::max(last.secondsSince(in.epoch), in.epoch.secondsSince(first)) / DAY;
        if (days > OLD_DAYS) {
            LOKI_WARNING("OrbitAnalyzer: the elements of " + in.name + " are up to " + std::to_string(std::lround(days))
                         + " days far from the times, SGP4 is then wrong by tens to thousands of km. Use new elements.");
        }
        p.earth = std::make_shared<const EarthOrientation>(first, last);
        p.orbit = std::make_unique<TleOrbit>(*in.tle, p.earth);
        return p;
    }
    const SkyTime from = in.epoch.secondsSince(first) < 0.0 ? in.epoch : first;
    const SkyTime to   = in.epoch.secondsSince(last) > 0.0 ? in.epoch : last;
    p.earth            = std::make_shared<const EarthOrientation>(from, to);
    p.orbit            = std::make_unique<NumericalOrbit>(in.epoch, in.state, forces, p.earth, first, last);
    return p;
}

/// Slope of the node in time by least squares, over whole turns of the angle [rad/s].
double nodeRateOf(const std::vector<OrbitPoint>& points)
{
    const double n = static_cast<double>(points.size());
    double       st = 0.0, sy = 0.0, stt = 0.0, sty = 0.0, node = points.front().elements.node;
    for (const OrbitPoint& p : points) {
        const double t = p.time.secondsSince(points.front().time) / HOUR;
        node += std::remainder(p.elements.node - node, 2.0 * std::numbers::pi);
        st += t;
        sy += node;
        stt += t * t;
        sty += t * node;
    }
    const double d = n * stt - st * st;
    return d > 0.0 ? (n * sty - st * sy) / d / HOUR : 0.0;
}

} // namespace

OrbitAnalyzer::OrbitAnalyzer(const OrbitAppConfig& cfg) : m_cfg(cfg), m_zone(cfg.orbit.timeZone) {}

void OrbitAnalyzer::run() const
{
    if (m_cfg.orbit.task == "fit") {
        runFit(loadPositions(m_cfg));
        return;
    }
    const std::vector<OrbitInput> orbits = loadOrbits(m_cfg);
    if (m_cfg.orbit.task == "elements") runElements(orbits);
    else if (m_cfg.orbit.task == "passes") runPasses(orbits);
    else if (m_cfg.orbit.task == "lagrange") runLagrange(orbits.front());
    else runOrbit(orbits.front());
}

SkyTime OrbitAnalyzer::_start(const OrbitInput& orbit) const
{
    const std::string& text = m_cfg.orbit.interval.start;
    return text.empty() ? orbit.epoch : m_zone.toTime(parseCalendar(text, "orbit.interval.start"));
}

OrbitTrack OrbitAnalyzer::track(const OrbitInput& in) const
{
    constexpr double MAX_POINTS = 100000.0;
    static const loki::math::Ellipsoid ellipsoid = loki::math::makeEllipsoid(loki::math::EllipsoidModel::GRS80);
    const OrbitConfig&  c      = m_cfg.orbit;
    const double        length = c.interval.hours * HOUR, step = c.interval.stepMinutes * MINUTE;
    const double        count  = std::floor(length / step * (1.0 + 1.0e-12));
    if (count < 1.0) throw DataException("orbit.interval.step_minutes is longer than the interval.");
    if (count > MAX_POINTS) throw DataException("More than 100000 positions, use a longer step_minutes.");
    const SkyTime       first  = _start(in), last = first.plusSeconds(length);
    const OrbitForces   forces = forcesOf(c.forces);
    const PreparedOrbit p      = prepared(in, forces, first, last);

    OrbitTrack           r;
    r.input                       = in;
    const OrbitState     start    = p.orbit->at(first);
    const KeplerianOrbit ellipse(first, start);
    for (int i = 0; i <= static_cast<int>(count); ++i) {
        OrbitPoint x;
        x.time            = first.plusSeconds(i * step);
        x.inertial        = p.orbit->at(x.time);
        x.fixed           = p.earth->toEarth(x.time, x.inertial);
        const GeodPoint g = ecef2geod({x.fixed.position.x(), x.fixed.position.y(), x.fixed.position.z()}, ellipsoid);
        x.latitude        = g.lat;
        x.longitude       = std::remainder(g.lon, 360.0);
        x.height          = g.h;
        x.sunlit          = isSunlit(x.inertial.position, p.earth->sun(x.time));
        x.elements        = elementsFromState(x.inertial);
        x.departure       = orbitDifference(x.inertial.position, ellipse.at(x.time));
        r.points.push_back(x);
    }
    r.nodeRate = nodeRateOf(r.points);

    const auto influence = [&](const std::string& name, const OrbitForces& f) {
        const NumericalOrbit one(first, start, f, p.earth, first, last);
        ForceInfluence       out{name, {}};
        for (const OrbitPoint& x : r.points) {
            out.distance.push_back((one.at(x.time).position - ellipse.at(x.time).position).norm());
        }
        r.influences.push_back(std::move(out));
    };
    if (forces.degree >= 2) influence("flattening", {2, true, false, false, false, 0.0});
    if (forces.degree >= 2) influence("gravity", {forces.degree, false, true, false, false, 0.0});
    if (forces.sun) influence("sun", {0, false, false, true, false, 0.0});
    if (forces.moon) influence("moon", {0, false, false, false, true, 0.0});
    if (forces.sunlight > 0.0) influence("sunlight", {0, false, false, false, false, forces.sunlight});
    return r;
}

MeanElementsTrack OrbitAnalyzer::meanElements(const OrbitInput& in) const
{
    constexpr double   MAX_POINTS = 100000.0;
    const OrbitConfig& c          = m_cfg.orbit;
    const double       length = c.interval.hours * HOUR, step = c.interval.stepMinutes * MINUTE;
    const double       count = std::floor(length / step + 1.0e-9);
    if (count > MAX_POINTS) throw DataException("More than 100000 times, use a longer step_minutes.");
    const SkyTime     first = _start(in), last = first.plusSeconds(length);
    const OrbitForces forces = forcesOf(c.forces);
    const OrbitState  start  = prepared(in, forces, first, first).orbit->at(first);
    const auto        earth  = std::make_shared<const EarthOrientation>(first, last);

    const LagrangeOrbit lagrange(first, start, forces, earth, last);
    MeanElementsTrack   r;
    r.input          = in;
    r.compared       = c.lagrange.compare;
    r.forces         = lagrange.forces();
    r.total          = lagrange.total();
    r.resonance      = lagrange.resonance();
    std::unique_ptr<const NumericalOrbit> numerical;
    if (r.compared) numerical = std::make_unique<NumericalOrbit>(first, start, forces, earth, first, last);

    // Vector to the perigee with the length e, from a direction that no node influences.
    const auto shape = [](const OrbitElements& e) {
        const double turn = e.perigee + e.node;
        return Eigen::Vector2d(e.eccentricity * std::cos(turn), e.eccentricity * std::sin(turn));
    };
    const auto normal = [](const OrbitElements& e) {
        const double s = std::sin(e.inclination);
        return Eigen::Vector3d(s * std::sin(e.node), -s * std::cos(e.node), std::cos(e.inclination));
    };
    for (int i = 0; i <= static_cast<int>(count); ++i) {
        MeanElementsPoint x;
        x.time = first.plusSeconds(i * step);
        x.mean = lagrange.mean(x.time);
        if (numerical) {
            const OrbitState state = numerical->at(x.time);
            x.osculating           = elementsFromState(state);
            x.numericalMean        = lagrange.meanOf(x.time, state);
            x.axis                 = x.mean.semiMajorAxis - x.numericalMean.semiMajorAxis;
            x.shape                = x.mean.semiMajorAxis * (shape(x.mean) - shape(x.numericalMean)).norm();
            x.plane                = x.mean.semiMajorAxis * (normal(x.mean) - normal(x.numericalMean)).norm();
        }
        r.points.push_back(x);
    }
    const OrbitElements& mean = r.points.front().mean;
    r.sunSynchronous          = sunSynchronousInclination(mean, forces.degree);
    r.track                   = trackRepetition(mean, r.total);
    return r;
}

SatellitePasses OrbitAnalyzer::passes(const OrbitInput& in) const
{
    const OrbitConfig&  c     = m_cfg.orbit;
    const SkyTime       first = _start(in), last = first.plusSeconds(c.interval.hours * HOUR);
    const PreparedOrbit p     = prepared(in, forcesOf(c.forces), first, last);
    const SatelliteView view(*p.orbit, *p.earth, siteOf(c.site));
    return {in, view.passes(first, last, c.minElevationDeg * TO_RAD)};
}

DeterminedOrbit OrbitAnalyzer::determine(const PositionInput& in) const
{
    const OrbitFitConfig& c = m_cfg.orbit.fit;
    OrbitFitOptions       options;
    options.forces           = forcesOf(m_cfg.orbit.forces);
    options.estimateSunlight = c.estimateSunlight;
    options.aPosteriori      = c.variance == "a_posteriori" || !in.knownAccuracy;
    options.removeOutliers   = c.outliers == "remove";
    options.significance     = c.significance;
    if (!in.knownAccuracy && c.variance == "a_priori") {
        LOKI_WARNING("OrbitAnalyzer: the positions have no accuracy, it is estimated from the residuals.");
    }
    DeterminedOrbit r{in, fitOrbit(in.positions, options, in.earth), {}};

    std::vector<ObservedPosition> used;
    for (std::size_t i = 0; i < in.positions.size(); ++i) {
        if (r.fit.residuals[i].used) used.push_back(in.positions[i]);
    }
    const auto add = [&](const std::string& name, const std::vector<OrbitResidual>& residuals, double rms) {
        ModelFit    m{name, rms, {}};
        std::size_t k = 0;
        for (const OrbitResidual& x : r.fit.residuals) {
            const bool known = x.used && !residuals.empty();
            m.distance.push_back(known ? residuals[k].difference.norm() : std::numeric_limits<double>::quiet_NaN());
            if (x.used) ++k;
        }
        r.models.push_back(std::move(m));
    };
    const auto attempt = [&](const std::string& name, const OrbitForces& forces) {
        try {
            const OrbitFit f = fitOrbit(used, {forces, false, true, false, options.significance}, in.earth);
            add(name, f.residuals, f.rms);
        } catch (const LOKIException&) {        // a simple model can be too far from the truth
            LOKI_WARNING("OrbitAnalyzer: the model '" + name + "' does not fit the positions at all.");
            add(name, {}, std::numeric_limits<double>::quiet_NaN());
        }
    };
    const OrbitForces& full = options.forces;
    OrbitForces        now{0, true, false, false, false, 0.0};
    attempt("ellipse", now);
    if (full.degree >= 2) {
        now.degree = 2;
        attempt("flattening", now);
        now.degree = full.degree;
        now.others = true;
        attempt("gravity", now);
    }
    if (full.moon) {
        now.moon = true;
        attempt("moon", now);
    }
    if (full.sun) {
        now.sun = true;
        attempt("sun", now);
    }
    if (r.fit.forces.sunlight != 0.0) {
        std::vector<OrbitResidual> mine;
        for (const OrbitResidual& x : r.fit.residuals) {
            if (x.used) mine.push_back(x);
        }
        add("sunlight", mine, r.fit.rms);
    }
    return r;
}

DeterminedOrbit OrbitAnalyzer::runFit(const PositionInput& positions) const
{
    DeterminedOrbit r = determine(positions);
    LOKI_INFO("OrbitAnalyzer: " + positions.name + ", " + std::to_string(positions.positions.size())
              + " positions fit to " + std::to_string(r.fit.rms) + " m");
    _writeFit(r);
    return r;
}

void OrbitAnalyzer::runElements(const std::vector<OrbitInput>& orbits) const { _writeElements(orbits); }

OrbitTrack OrbitAnalyzer::runOrbit(const OrbitInput& orbit) const
{
    OrbitTrack r = track(orbit);
    LOKI_INFO("OrbitAnalyzer: " + orbit.name + ", " + std::to_string(r.points.size()) + " positions");
    _writeOrbit(r);
    return r;
}

std::vector<SatellitePasses> OrbitAnalyzer::runPasses(const std::vector<OrbitInput>& orbits) const
{
    constexpr std::size_t MAX_SATELLITES = 200;
    if (orbits.size() > MAX_SATELLITES) {
        throw DataException("The file has more than 200 satellites, choose one by orbit.satellite.");
    }
    std::vector<SatellitePasses> out;
    for (const OrbitInput& o : orbits) {
        try {
            out.push_back(passes(o));
        } catch (const DataException& e) {
            if (orbits.size() == 1) throw;
            LOKI_WARNING("OrbitAnalyzer: " + o.name + " is left out. " + e.what());
            continue;
        }
        LOKI_INFO("OrbitAnalyzer: " + o.name + ", " + std::to_string(out.back().passes.size()) + " passes");
    }
    _writePasses(out);
    return out;
}

MeanElementsTrack OrbitAnalyzer::runLagrange(const OrbitInput& orbit) const
{
    MeanElementsTrack r = meanElements(orbit);
    LOKI_INFO("OrbitAnalyzer: mean elements of " + r.input.name + " at " + std::to_string(r.points.size()) + " times.");
    _writeLagrange(r);
    return r;
}

std::string OrbitAnalyzer::_dataset() const
{
    std::string name = std::filesystem::path(m_cfg.orbit.file).stem().string();
    if (m_cfg.orbit.satellite.empty()) return name;
    name += "_" + m_cfg.orbit.satellite;
    for (char& ch : name) {
        if (!std::isalnum(static_cast<unsigned char>(ch)) && ch != '-') ch = '_';
    }
    return name;
}

} // namespace loki::geodesy
