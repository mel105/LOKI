#include <loki/geodesy/satelliteOrbit.hpp>

#include <loki/core/exceptions.hpp>

#include <SGP4.h>
#include <erfa.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <string>
#include <utility>

using namespace loki;

namespace loki::geodesy {

namespace {

constexpr double GM_SUN       = 1.32712440041e20;       // m^3/s^2, DE440
constexpr double GM_MOON      = 4.902800118e12;
constexpr double STEP_ANGLE   = 0.045;                  // rad of the orbit between two nodes
constexpr double MAX_STEP     = 900.0;                  // s
constexpr double MAX_RADIUS   = 2.0e8;                  // m, farther the Moon is not a small force
constexpr double EARTH_LOWEST = 6.3567e6;               // m, radius at the poles
constexpr double TOLERANCE    = 1.0e-3;                 // s
constexpr double LIGHT_STEP   = 10.0;                   // s, at the edge of the shadow
constexpr double SUN_PRESSURE = 1361.0 / 299792458.0;   // N/m^2 on a black surface at 1 au
constexpr double SUN_DISTANCE = 1.495978707e11;         // m, 1 au

/// Attraction of a far body: of the satellite minus that of the Earth.
Eigen::Vector3d tide(const Eigen::Vector3d& body, double gm, const Eigen::Vector3d& position)
{
    const Eigen::Vector3d d = body - position;
    return gm * (d / std::pow(d.norm(), 3) - body / std::pow(body.norm(), 3));
}

/// Acceleration by the pressure of the sunlight.
Eigen::Vector3d sunPressure(const Eigen::Vector3d& sun, double areaToMass, const Eigen::Vector3d& position)
{
    const Eigen::Vector3d d     = position - sun;
    const double          ratio = SUN_DISTANCE / d.norm();
    return sunlitFraction(position, sun) * SUN_PRESSURE * areaToMass * ratio * ratio * d.normalized();
}

} // namespace

// ---- KeplerianOrbit --------------------------------------------------------------------

KeplerianOrbit::KeplerianOrbit(const SkyTime& epoch, const OrbitState& state)
    : m_epoch(epoch), m_elements(elementsFromState(state))
{
}

OrbitState KeplerianOrbit::at(const SkyTime& time) const
{
    return stateFromElements(movedAlong(m_elements, time.secondsSince(m_epoch)));
}

// ---- NumericalOrbit --------------------------------------------------------------------

NumericalOrbit::NumericalOrbit(const SkyTime& epoch, const OrbitState& state, const OrbitForces& forces,
                               std::shared_ptr<const EarthOrientation> earth, const SkyTime& first,
                               const SkyTime& last)
    : m_epoch(epoch), m_forces(forces), m_field(forces.degree, forces.flattening, forces.others),
      m_earth(std::move(earth))
{
    m_nodes = _integrate(state, std::min(0.0, first.secondsSince(epoch)));
    std::reverse(m_nodes.begin(), m_nodes.end());
    m_nodes.pop_back();                         // the epoch is in both parts
    const std::vector<Node> after = _integrate(state, std::max(0.0, last.secondsSince(epoch)));
    m_nodes.insert(m_nodes.end(), after.begin(), after.end());
}

Eigen::Vector3d NumericalOrbit::_acceleration(double t, const Eigen::Vector3d& position) const
{
    const SkyTime   time = m_epoch.plusSeconds(t);
    Eigen::Vector3d sum;
    if (m_forces.degree > 0) {
        const Eigen::Matrix3d R = m_earth->toEarth(time);
        sum = R.transpose() * m_field.acceleration(R * position);
    } else {
        sum = m_field.acceleration(position);
    }
    if (m_forces.sun) sum += tide(m_earth->sun(time), GM_SUN, position);
    if (m_forces.moon) sum += tide(m_earth->moon(time), GM_MOON, position);
    if (m_forces.sunlight != 0.0) sum += sunPressure(m_earth->sun(time), m_forces.sunlight, position);
    return sum;
}

// Modified midpoint rule with 2, 4, ... substeps, its error has only even powers of the substep.
OrbitState NumericalOrbit::_step(double t, const OrbitState& from, double length) const
{
    constexpr int COLUMNS = 6;
    using Vector6 = Eigen::Matrix<double, 6, 1>;
    const auto slope = [this](double at, const Vector6& y) {
        Vector6 f;
        f << y.tail<3>(), _acceleration(at, y.head<3>());
        return f;
    };
    Vector6 start;
    start << from.position, from.velocity;
    const Vector6                first = slope(t, start);
    std::array<Vector6, COLUMNS> table;
    for (int k = 0; k < COLUMNS; ++k) {
        const int    n = 2 * (k + 1);
        const double h = length / n;
        Vector6      a = start, b = start + h * first;
        for (int i = 1; i < n; ++i) {
            const Vector6 next = a + 2.0 * h * slope(t + i * h, b);
            a = b;
            b = next;
        }
        Vector6 best = 0.5 * (a + b + h * slope(t + length, b));
        // Extrapolation to the substep 0; the table holds the previous row of the scheme of Neville.
        for (int j = 1; j <= k; ++j) {
            const double  ratio  = static_cast<double>(k + 1) / (k + 1 - j);
            const Vector6 better = best + (best - table[static_cast<std::size_t>(j - 1)]) / (ratio * ratio - 1.0);
            table[static_cast<std::size_t>(j - 1)] = best;
            best = better;
        }
        table[static_cast<std::size_t>(k)] = best;
    }
    return {table.back().head<3>(), table.back().tail<3>()};
}

std::vector<NumericalOrbit::Node> NumericalOrbit::_integrate(const OrbitState& state, double end) const
{
    std::vector<Node> out{{0.0, state, _acceleration(0.0, state.position)}};
    while (std::abs(end - out.back().t) > 0.0) {
        const Node&  n    = out.back();
        const double r    = n.state.position.norm();
        if (r < EARTH_LOWEST) {
            throw DataException("The satellite falls to the Earth, at " + m_epoch.plusSeconds(n.t).text(TimeScale::UTC, 0)
                                + " UTC.");
        }
        if (!(r < MAX_RADIUS)) throw DataException("The satellite is farther than 200000 km from the Earth.");
        const double rest = end - n.t;
        double       h    = std::min(MAX_STEP, STEP_ANGLE * std::sqrt(r * r * r / EARTH_GM));
        h                 = std::min(h, std::abs(rest));
        const auto light = [this](const Node& x) {
            return sunlitFraction(x.state.position, m_earth->sun(m_epoch.plusSeconds(x.t)));
        };
        Node next;
        while (true) {
            next.t     = h == std::abs(rest) ? end : n.t + std::copysign(h, rest);
            next.state = _step(n.t, n.state, next.t - n.t);
            // The force changes suddenly in the shadow, long steps would not see where.
            if (m_forces.sunlight == 0.0 || h <= LIGHT_STEP || light(n) == light(next)) break;
            h = std::max(0.5 * h, LIGHT_STEP);
        }
        next.acceleration = _acceleration(next.t, next.state.position);
        out.push_back(next);
    }
    return out;
}

// Polynomial of the fifth degree with the position, velocity and acceleration of both nodes.
OrbitState NumericalOrbit::at(const SkyTime& time) const
{
    const double t = time.secondsSince(m_epoch);
    if (!(t >= m_nodes.front().t - TOLERANCE && t <= m_nodes.back().t + TOLERANCE)) {
        throw DataException("NumericalOrbit: the time is outside the computed interval.");
    }
    if (m_nodes.size() == 1) return m_nodes.front().state;
    auto after = std::upper_bound(m_nodes.begin(), m_nodes.end(), t, [](double v, const Node& n) { return v < n.t; });
    after      = std::clamp(after, m_nodes.begin() + 1, m_nodes.end() - 1);
    const Node&  a = *(after - 1);
    const Node&  b = *after;
    const double h = b.t - a.t, u = (t - a.t) / h;
    const Eigen::Vector3d c1 = h * a.state.velocity, c2 = 0.5 * h * h * a.acceleration;
    const Eigen::Vector3d p  = b.state.position - a.state.position - c1 - c2;
    const Eigen::Vector3d q  = h * b.state.velocity - c1 - 2.0 * c2;
    const Eigen::Vector3d w  = h * h * b.acceleration - 2.0 * c2;
    const Eigen::Vector3d c3 = 10.0 * p - 4.0 * q + 0.5 * w;
    const Eigen::Vector3d c4 = -15.0 * p + 7.0 * q - w;
    const Eigen::Vector3d c5 = 6.0 * p - 3.0 * q + 0.5 * w;
    OrbitState s;
    s.position = a.state.position + u * (c1 + u * (c2 + u * (c3 + u * (c4 + u * c5))));
    s.velocity = (c1 + u * (2.0 * c2 + u * (3.0 * c3 + u * (4.0 * c4 + u * 5.0 * c5)))) / h;
    return s;
}

// ---- TleOrbit --------------------------------------------------------------------------

struct TleOrbit::Model {
    elsetrec record{};
};

namespace {

void requireNoError(const elsetrec& record)
{
    if (record.error == 0) return;
    std::string why = "the elements are wrong";
    if (record.error == 1 || record.error == 3) why = "the eccentricity left the range 0 - 1";
    if (record.error == 2) why = "the mean motion is negative";
    if (record.error == 4) why = "the orbit is not an ellipse";
    if (record.error == 6) why = "the satellite has fallen to the Earth";
    throw DataException("SGP4: " + why + " (satellite " + record.satnum + ").");
}

} // namespace

TleOrbit::TleOrbit(const TwoLineElements& el, std::shared_ptr<const EarthOrientation> earth)
    : m_epoch(el.epoch), m_earth(std::move(earth))
{
    constexpr double TWO_PI = 2.0 * std::numbers::pi, MINUTES = 1440.0, JD_1950 = 2433281.5;
    constexpr std::size_t NUMBER_LENGTH = 5;
    auto                  model  = std::make_unique<Model>();
    const std::string     number = el.number.substr(0, NUMBER_LENGTH);
    const JulianDate      date   = el.epoch.julianDate(TimeScale::UTC);
    SGP4Funcs::sgp4init(wgs72, 'i', number.c_str(), (date.day - JD_1950) + date.fraction, el.drag,
                        el.meanMotionRate * TWO_PI / (MINUTES * MINUTES),
                        el.meanMotionRate2 * TWO_PI / (MINUTES * MINUTES * MINUTES), el.eccentricity, el.perigee,
                        el.inclination, el.meanAnomaly, el.meanMotion * TWO_PI / MINUTES, el.node, model->record);
    requireNoError(model->record);
    m_model = std::move(model);
}

TleOrbit::~TleOrbit() = default;

OrbitState TleOrbit::teme(const SkyTime& time) const
{
    constexpr double KM = 1000.0, MINUTE = 60.0;
    elsetrec         record = m_model->record;      // SGP4 writes to it
    double           r[3]{}, v[3]{};
    SGP4Funcs::sgp4(record, time.secondsSince(m_epoch) / MINUTE, r, v);
    requireNoError(record);
    return {KM * Eigen::Vector3d(r[0], r[1], r[2]), KM * Eigen::Vector3d(v[0], v[1], v[2])};
}

OrbitState TleOrbit::at(const SkyTime& time) const
{
    // From TEME to the Earth by the mean sidereal time of 1982, which belongs to SGP4.
    const JulianDate      ut1   = time.julianDate(TimeScale::UT1);
    const double          angle = eraGmst82(ut1.day, ut1.fraction);
    const Eigen::Matrix3d turn  = m_earth->toEarth(time).transpose()
                                 * Eigen::AngleAxisd(-angle, Eigen::Vector3d::UnitZ()).toRotationMatrix();
    const OrbitState s = teme(time);
    return {turn * s.position, turn * s.velocity};
}

} // namespace loki::geodesy
