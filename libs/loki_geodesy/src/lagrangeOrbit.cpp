#include <loki/geodesy/lagrangeOrbit.hpp>

#include "farForces.hpp"

#include <loki/core/exceptions.hpp>

#include <algorithm>
#include <cmath>
#include <functional>
#include <numbers>
#include <numeric>
#include <utility>

using namespace loki;

namespace loki::geodesy {

namespace {

using Vector6 = Eigen::Matrix<double, 6, 1>;
using Matrix6 = Eigen::Matrix<double, 6, 6>;
using Table   = Eigen::Matrix<double, 6, Eigen::Dynamic>;

constexpr double PI             = std::numbers::pi;
constexpr double DAY            = 86400.0;
constexpr double STEP           = 0.5 * DAY;
constexpr double TOLERANCE      = 1.0e-3;               // s
constexpr double EARTH_LOWEST   = 6.3567e6;             // m, radius at the poles
constexpr double EQUATOR        = 6378137.0;            // m
constexpr double EARTH_ROTATION = 7.292115146706979e-5; // rad/s
constexpr double MAX_TILT       = 179.0 * PI / 180.0;   // tan(i/2) of the elements grows to infinity
constexpr int    SHADOW_POINTS  = 240;                  // of a revolution, the shadow has sharp edges
constexpr int    MAX_POINTS     = 720;
constexpr int    CYCLE_DAYS     = 5;                    // the longest common period of the satellite and the Earth
constexpr int    CYCLE_TURNS    = 20;
constexpr double SLOW           = 8.0;                  // a resonance lasts longer than so many of its cycles

// Order of the elements in the vectors.
enum : Eigen::Index { A, H, K, P, Q, L };

double wrapped(double angle)
{
    const double a = std::fmod(angle, 2.0 * PI);
    return a < 0.0 ? a + 2.0 * PI : a;
}

Vector6 fromKepler(const OrbitElements& e)
{
    if (!(e.inclination < MAX_TILT)) {
        throw DataException("LagrangeOrbit: the inclination must be less than 179 degrees.");
    }
    const double turn = e.perigee + e.node, tilt = std::tan(0.5 * e.inclination);
    Vector6      x;
    x << e.semiMajorAxis, e.eccentricity * std::sin(turn), e.eccentricity * std::cos(turn), tilt * std::sin(e.node),
        tilt * std::cos(e.node), e.meanAnomaly + turn;
    return x;
}

OrbitElements toKepler(const Vector6& x)
{
    OrbitElements e;
    const double  turn = std::atan2(x[H], x[K]);
    e.semiMajorAxis    = x[A];
    e.eccentricity     = std::hypot(x[H], x[K]);
    e.inclination      = 2.0 * std::atan(std::hypot(x[P], x[Q]));
    e.node             = wrapped(std::atan2(x[P], x[Q]));
    e.perigee          = wrapped(turn - e.node);
    e.meanAnomaly      = wrapped(x[L] - turn);
    return e;
}

/// Rates of the Keplerian elements; l without the mean motion.
ElementRates keplerRates(const Vector6& x, const Vector6& rate)
{
    ElementRates out;
    const double ee = x[H] * x[H] + x[K] * x[K], tt = x[P] * x[P] + x[Q] * x[Q];
    const double e = std::sqrt(ee), t = std::sqrt(tt);
    const double turn = ee > 0.0 ? (x[K] * rate[H] - x[H] * rate[K]) / ee : 0.0;
    out.semiMajorAxis = rate[A];
    out.eccentricity  = e > 0.0 ? (x[H] * rate[H] + x[K] * rate[K]) / e : std::hypot(rate[H], rate[K]);
    out.inclination   = t > 0.0 ? 2.0 * (x[P] * rate[P] + x[Q] * rate[Q]) / (t * (1.0 + tt)) : 0.0;
    out.node          = tt > 0.0 ? (x[Q] * rate[P] - x[P] * rate[Q]) / tt : 0.0;
    out.perigee       = turn - out.node;
    out.meanAnomaly   = rate[L] - turn;
    return out;
}

double motion(double a) { return std::sqrt(EARTH_GM / (a * a * a)); }

/// Equation of Kepler for the longitudes: l = F + h cos F - k sin F.
double eccentricLongitude(const Vector6& x)
{
    const double turn = std::atan2(x[H], x[K]);
    return turn + eccentricAnomaly(x[L] - turn, std::hypot(x[H], x[K]));
}

/// Position on the ellipse and its derivatives by the elements.
struct Place {
    Eigen::Vector3d             position;
    Eigen::Matrix<double, 3, 6> partials;
};

Place placeOf(const Vector6& x)
{
    const double a = x[A], h = x[H], k = x[K], p = x[P], q = x[Q];
    const double F = eccentricLongitude(x), c = std::cos(F), s = std::sin(F);
    const double B = std::sqrt(1.0 - h * h - k * k), b = 1.0 / (1.0 + B), db = b * b / B;
    const double C = 1.0 + p * p + q * q;

    const Eigen::Vector3d f = Eigen::Vector3d(1.0 - p * p + q * q, 2.0 * p * q, -2.0 * p) / C;
    const Eigen::Vector3d g = Eigen::Vector3d(2.0 * p * q, 1.0 + p * p - q * q, 2.0 * q) / C;
    const Eigen::Vector3d w = Eigen::Vector3d(2.0 * p, -2.0 * q, 1.0 - p * p - q * q) / C;

    const double X = a * ((1.0 - h * h * b) * c + h * k * b * s - k);
    const double Y = a * ((1.0 - k * k * b) * s + h * k * b * c - h);
    const double ratio = 1.0 / (1.0 - h * s - k * c);       // a / r

    // By F, and by h and k with F fixed.
    const Eigen::Vector3d byF = a * ((h * k * b * c - (1.0 - h * h * b) * s) * f
                                     + ((1.0 - k * k * b) * c - h * k * b * s) * g);
    const double XH = a * (-2.0 * h * b * c - h * h * h * db * c + k * b * s + h * h * k * db * s);
    const double YH = a * (-k * k * h * db * s + k * b * c + h * h * k * db * c - 1.0);
    const double XK = a * (-h * h * k * db * c + h * b * s + h * k * k * db * s - 1.0);
    const double YK = a * (-2.0 * k * b * s - k * k * k * db * s + h * b * c + h * k * k * db * c);

    Place out;
    out.position        = X * f + Y * g;
    out.partials.col(A) = out.position / a;
    out.partials.col(H) = XH * f + YH * g - ratio * c * byF;
    out.partials.col(K) = XK * f + YK * g + ratio * s * byF;
    out.partials.col(P) = 2.0 / C * (q * (Y * f - X * g) - X * w);
    out.partials.col(Q) = 2.0 / C * (p * (X * g - Y * f) + Y * w);
    out.partials.col(L) = ratio * byF;
    return out;
}

/// The equations of Lagrange: rates of the elements = this matrix * derivatives of R.
Matrix6 lagrangeMatrix(const Vector6& x)
{
    const double h = x[H], k = x[K], p = x[P], q = x[Q];
    const double S = std::sqrt(EARTH_GM * x[A]), B = std::sqrt(1.0 - h * h - k * k), C = 1.0 + p * p + q * q;
    const double tilt = C / (2.0 * S * B);
    Matrix6      m    = Matrix6::Zero();
    const auto   set  = [&m](Eigen::Index i, Eigen::Index j, double value) {
        m(i, j) = value;
        m(j, i) = -value;
    };
    set(A, L, 2.0 * x[A] / S);
    set(H, K, B / S);
    set(H, L, -h * B / (S * (1.0 + B)));
    set(K, L, -k * B / (S * (1.0 + B)));
    set(H, P, k * p * tilt);
    set(H, Q, k * q * tilt);
    set(K, P, -h * p * tilt);
    set(K, Q, -h * q * tilt);
    set(P, L, -p * tilt);
    set(Q, L, -q * tilt);
    set(P, Q, 0.5 * C * tilt);
    return m;
}

/// Points of one revolution for an exact average of a potential.
int pointsFor(double e, int degree, bool shadow)
{
    constexpr double PRECISION = 1.0e-12;
    // The terms of the series in the eccentric longitude fall like powers of this ratio.
    const double ratio = e / (1.0 + std::sqrt(1.0 - e * e));
    const double more  = ratio > 0.0 ? 2.0 * std::log(PRECISION) / std::log(ratio) : 0.0;
    int          n     = 2 * (degree + 8) + static_cast<int>(std::ceil(more));
    if (shadow) n = std::max(n, SHADOW_POINTS);
    return std::min(n + n % 2, MAX_POINTS);
}

/// Integral of a periodic function from its values at even steps of an angle; its mean value does not count.
Table integral(const Table& values, double length)
{
    const Eigen::Index  n = values.cols();
    std::vector<double> sine, kernel(static_cast<std::size_t>(n), 0.0);
    for (Eigen::Index d = 0; d < n; ++d) sine.push_back(std::sin(2.0 * PI * static_cast<double>(d) / static_cast<double>(n)));
    for (Eigen::Index d = 0; d < n; ++d) {
        double sum = 0.0;
        for (Eigen::Index m = 1; m < n / 2; ++m) sum += sine[static_cast<std::size_t>((m * d) % n)] / static_cast<double>(m);
        kernel[static_cast<std::size_t>(d)] = sum * length / (PI * static_cast<double>(n));
    }
    Eigen::MatrixXd circulant(n, n);
    for (Eigen::Index i = 0; i < n; ++i) {
        for (Eigen::Index j = 0; j < n; ++j) circulant(j, i) = kernel[static_cast<std::size_t>((i - j + n) % n)];
    }
    return values * circulant;
}

/// Path of the average: even steps of the eccentric longitude from the place of the satellite.
struct Path {
    double              length;     ///< Of the eccentric longitude [rad].
    std::vector<double> ahead;      ///< Mean longitude minus that of the satellite [rad].
    Eigen::VectorXd     weight;     ///< r / a divided by the number of points, the sum is 1.
};

Path pathOf(const Vector6& x, int pointsOfTurn, int turns)
{
    const int    n = pointsOfTurn * turns;
    const double F = eccentricLongitude(x);
    const double l = F + x[H] * std::cos(F) - x[K] * std::sin(F);
    Path         path{2.0 * PI * turns, {}, Eigen::VectorXd(n)};
    for (int i = 0; i < n; ++i) {
        const double u = F + path.length * i / n, c = std::cos(u), s = std::sin(u);
        path.ahead.push_back(u + x[H] * c - x[K] * s - l);
        path.weight[i] = (1.0 - x[H] * s - x[K] * c) / n;
    }
    return path;
}

std::string nameOf(int kind)
{
    constexpr const char* NAMES[] = {"flattening", "zonal", "resonance", "sun", "moon", "sunlight"};
    return NAMES[kind];
}

} // namespace

// ---- LagrangeOrbit ---------------------------------------------------------------------

LagrangeOrbit::LagrangeOrbit(const SkyTime& first, const OrbitState& state, const OrbitForces& forces,
                             std::shared_ptr<const EarthOrientation> earth, const SkyTime& last)
    : m_first(first), m_forces(forces), m_earth(std::move(earth))
{
    const double length = last.secondsSince(first);
    if (!(length >= 0.0)) throw DataException("LagrangeOrbit: the end of the interval is before its beginning.");
    if (forces.degree >= 2 && forces.flattening) {
        m_parts.push_back({Kind::FLATTENING, std::make_shared<const GravityField>(2, true, false), nullptr});
    }
    if (forces.degree >= 3 && forces.others) {
        m_parts.push_back({Kind::ZONAL, std::make_shared<const GravityField>(forces.degree, false, true, 0), nullptr});
    }
    if (forces.sun) m_parts.push_back({Kind::SUN, nullptr, nullptr});
    if (forces.moon) m_parts.push_back({Kind::MOON, nullptr, nullptr});
    if (forces.sunlight != 0.0) m_parts.push_back({Kind::SUNLIGHT, nullptr, nullptr});
    const Vector6 osculating = fromKepler(elementsFromState(state));
    _findCycle(_meanOf(first, osculating));

    Vector6    x     = _start(state);
    const int  steps = std::max(1, static_cast<int>(std::ceil(length / STEP)));
    const double h   = length / steps;
    Table      sum   = Table::Zero(6, static_cast<Eigen::Index>(m_parts.size()));
    const auto slope = [this](double t, const Vector6& y, Table* parts) {
        const Table rates = _average(m_first.plusSeconds(t), y, m_parts, true).rates;
        if (parts) *parts = rates;
        Vector6 f = rates.rowwise().sum();
        f[L] += motion(y[A]);
        return f;
    };
    for (int i = 0; i <= steps; ++i) {
        const double  t = i * h;
        Table         parts;
        const Vector6 k1 = slope(t, x, &parts);
        m_nodes.push_back({t, x, k1});
        const double weight = (i == 0 || i == steps ? 0.5 : 1.0) / steps;
        for (std::size_t j = 0; j < m_parts.size(); ++j) {
            const ElementRates r = keplerRates(x, parts.col(static_cast<Eigen::Index>(j)));
            Vector6            v;
            v << r.semiMajorAxis, r.eccentricity, r.inclination, r.node, r.perigee, r.meanAnomaly;
            sum.col(static_cast<Eigen::Index>(j)) += weight * v;
        }
        if (i == steps) break;
        const Vector6 k2 = slope(t + 0.5 * h, x + 0.5 * h * k1, nullptr);
        const Vector6 k3 = slope(t + 0.5 * h, x + 0.5 * h * k2, nullptr);
        const Vector6 k4 = slope(t + h, x + h * k3, nullptr);
        x += h / 6.0 * (k1 + 2.0 * k2 + 2.0 * k3 + k4);
        if (x[A] * (1.0 - std::hypot(x[H], x[K])) < EARTH_LOWEST) {
            throw DataException("The satellite falls to the Earth, at "
                                + m_first.plusSeconds(t + h).text(TimeScale::UTC, 0) + " UTC.");
        }
    }
    for (std::size_t j = 0; j < m_parts.size(); ++j) {
        const Vector6 v = sum.col(static_cast<Eigen::Index>(j));
        m_rates.push_back({nameOf(static_cast<int>(m_parts[j].kind)), {v[0], v[1], v[2], v[3], v[4], v[5]}});
    }
}

// The satellite makes p revolutions while the Earth turns q times under the plane of its orbit. Terms of
// the order p and its multiples then push the satellite at the same places again and again.
// In the other orbits these terms only make periodic changes, a near cycle is enough for them.
void LagrangeOrbit::_findCycle(const Vector6& mean)
{
    if (m_forces.degree < 2 || !m_forces.others) return;
    const Vector6      rate    = _average(m_first, mean, m_parts, false).rates.rowwise().sum();
    const ElementRates turn    = keplerRates(mean, rate);
    const double       run     = motion(mean[A]) + rate[L] - turn.node;     // from node to node
    const double       day     = EARTH_ROTATION - turn.node;
    double             nearest = 1.0;
    for (int q = 1; q <= CYCLE_DAYS; ++q) {
        const int p = static_cast<int>(std::lround(run / day * q));
        if (p < 1 || p > CYCLE_TURNS) continue;
        const double rest = std::abs(q * run - p * day) / (q * run);
        if (!(rest < nearest)) continue;
        nearest     = rest;
        m_cycle     = {p, q};
        m_resonance = p <= m_forces.degree && rest * run * q * SLOW * q < day;
        if (m_resonance) break;
    }
    if (m_cycle.revolutions == 0) return;
    const Part part{Kind::RESONANCE, std::make_shared<const GravityField>(m_forces.degree, false, true),
                    std::make_shared<const GravityField>(m_forces.degree, false, true, 0)};
    if (m_resonance) {
        const auto after = std::find_if(m_parts.begin(), m_parts.end(), [](const Part& x) { return x.kind > Kind::RESONANCE; });
        m_parts.insert(after, part);
    } else {
        m_daily.push_back(part);
    }
}

// The second order of the periodic changes stays in the elements from one state (tens of metres in the
// semi-major axis of a low satellite). Its mean value over a revolution is zero.
LagrangeOrbit::Vector6 LagrangeOrbit::_start(const OrbitState& state) const
{
    constexpr int  SAMPLES = 24;
    const Vector6  x       = _meanOf(m_first, fromKepler(elementsFromState(state)));
    Vector6        rate    = _average(m_first, x, m_parts, true).rates.rowwise().sum();
    rate[L] += motion(x[A]);
    const double         period = 2.0 * PI / rate[L];
    const SkyTime        end    = m_first.plusSeconds(period);
    const auto           earth  = std::make_shared<const EarthOrientation>(m_first, end);
    const NumericalOrbit orbit(m_first, state, m_forces, earth, m_first, end);
    LagrangeOrbit        here(*this);
    here.m_earth = earth;       // the interval of the caller can be shorter than a revolution
    // The Moon moves during the revolution, so the rates change too.
    Vector6 after = here._average(end, x + period * rate, m_parts, true).rates.rowwise().sum();
    after[L] += motion(x[A]);
    const Vector6 change = (after - rate) / (2.0 * period);
    Vector6       sum    = Vector6::Zero();
    for (int i = 0; i < SAMPLES; ++i) {
        const double  t    = period * i / SAMPLES;
        const SkyTime time = m_first.plusSeconds(t);
        Vector6       d    = here._meanOf(time, fromKepler(elementsFromState(orbit.at(time)))) - (x + t * (rate + t * change));
        d[L]               = std::remainder(d[L], 2.0 * PI);
        sum += d;
    }
    return x + sum / SAMPLES;
}

LagrangeOrbit::Averages LagrangeOrbit::_average(const SkyTime& time, const Vector6& mean,
                                                const std::vector<Part>& forces, bool secondOrder) const
{
    if (!(mean[A] > 0.0) || !(std::hypot(mean[H], mean[K]) < 1.0)) {
        throw DataException("LagrangeOrbit: the orbit is not an ellipse.");
    }
    const Eigen::Index    parts = static_cast<Eigen::Index>(forces.size());
    const bool            cycle = std::any_of(forces.begin(), forces.end(), [](const Part& p) { return p.kind == Kind::RESONANCE; });
    const int             turns = cycle ? m_cycle.revolutions : 1;
    const double          earth = cycle ? static_cast<double>(m_cycle.days) / turns : 0.0;
    const Path            path  = pathOf(mean, pointsFor(std::hypot(mean[H], mean[K]), m_forces.degree, m_forces.sunlight != 0.0), turns);
    const Eigen::Index    n     = path.weight.size();
    const Eigen::Matrix3d R     = m_earth->toEarth(time);
    const Eigen::Vector3d sun   = m_earth->sun(time), moon = m_earth->moon(time);

    const auto acceleration = [&](const Part& part, const Eigen::Vector3d& r, double ahead) -> Eigen::Vector3d {
        const auto attraction = [&](const GravityField& field, const Eigen::Vector3d& x) {
            static const GravityField POINT(0);
            return Eigen::Vector3d(field.acceleration(x) - POINT.acceleration(x));
        };
        switch (part.kind) {
        case Kind::SUN: return tide(sun, GM_SUN, r);
        case Kind::MOON: return tide(moon, GM_MOON, r);
        case Kind::SUNLIGHT: return sunPressure(sun, m_forces.sunlight, r);
        case Kind::RESONANCE: {
            const Eigen::Matrix3d turned = Eigen::AngleAxisd(-ahead * earth, Eigen::Vector3d::UnitZ()).toRotationMatrix() * R;
            const Eigen::Vector3d x      = turned * r;
            return turned.transpose() * (part.field->acceleration(x) - part.zonal->acceleration(x));
        }
        default: return R.transpose() * attraction(*part.field, R * r);
        }
    };

    // Rates of every force along the path, from elements that may differ from the mean ones.
    const auto along = [&](const Table* change) {
        std::vector<Table> out(static_cast<std::size_t>(parts), Table(6, n));
        for (Eigen::Index i = 0; i < n; ++i) {
            const double ahead = path.ahead[static_cast<std::size_t>(i)];
            Vector6      x     = mean;
            x[L] += ahead;
            if (change) x += change->col(i);
            const Place                       place = placeOf(x);
            const Eigen::Matrix<double, 6, 3> turn  = lagrangeMatrix(x) * place.partials.transpose();
            for (std::size_t j = 0; j < forces.size(); ++j) {
                out[j].col(i) = turn * acceleration(forces[j], place.position, ahead);
            }
        }
        return out;
    };
    const auto averages = [&](const std::vector<Table>& rates) {
        Table out(6, parts);
        for (Eigen::Index j = 0; j < parts; ++j) out.col(j) = rates[static_cast<std::size_t>(j)] * path.weight;
        return out;
    };

    Averages out;
    if (parts == 0) {
        out.rates    = Table::Zero(6, 0);
        out.periodic = Vector6::Zero();
        return out;
    }
    std::vector<Table> rates = along(nullptr);
    out.rates                = averages(rates);

    // Periodic changes: integral of the rates without their average over the mean longitude.
    const double speed    = motion(mean[A]);
    Table        rest     = Table::Zero(6, n);
    for (const Table& r : rates) rest += r;
    rest.colwise() -= Vector6(out.rates.rowwise().sum());
    const auto   integrated = [&](Table values) {
        for (Eigen::Index i = 0; i < n; ++i) values.col(i) *= path.weight[i] * static_cast<double>(n) / speed;
        Table result = integral(values, path.length);
        result.colwise() -= Vector6(result * path.weight);
        return result;
    };
    Table periodic = integrated(rest);
    // The mean motion follows the semi-major axis.
    Table follow  = Table::Zero(6, n);
    follow.row(L) = -1.5 * speed / mean[A] * periodic.row(A);
    periodic += integrated(follow);
    out.periodic = periodic.col(0);
    if (!secondOrder) return out;

    out.rates = averages(along(&periodic));
    out.rates(L, 0) += 15.0 / 8.0 * speed / (mean[A] * mean[A]) * periodic.row(A).array().square().matrix().dot(path.weight);
    return out;
}

LagrangeOrbit::Vector6 LagrangeOrbit::_meanOf(const SkyTime& time, const Vector6& osculating) const
{
    constexpr int ROUNDS = 4;
    Vector6       mean = osculating, daily = Vector6::Zero();
    for (int i = 0; i < ROUNDS; ++i) {
        mean = osculating - _average(time, mean, m_parts, false).periodic - daily;
        if (i == 0 && !m_daily.empty()) daily = _average(time, mean, m_daily, false).periodic;
    }
    return mean;
}

OrbitElements LagrangeOrbit::mean(const SkyTime& time) const
{
    const double t = time.secondsSince(m_first);
    if (!(t >= -TOLERANCE && t <= m_nodes.back().t + TOLERANCE)) {
        throw DataException("LagrangeOrbit: the time is outside the computed interval.");
    }
    if (m_nodes.back().t == 0.0) return toKepler(m_nodes.front().x);
    auto after = std::upper_bound(m_nodes.begin(), m_nodes.end(), t, [](double v, const Node& n) { return v < n.t; });
    after      = std::clamp(after, m_nodes.begin() + 1, m_nodes.end() - 1);
    const Node&   a = *(after - 1);
    const Node&   b = *after;
    const double  h = b.t - a.t, u = (t - a.t) / h;
    const Vector6 c = b.x - a.x;
    return toKepler(a.x + u * (h * a.rate + u * (3.0 * c - h * (2.0 * a.rate + b.rate) + u * (h * (a.rate + b.rate) - 2.0 * c))));
}

OrbitElements LagrangeOrbit::meanOf(const SkyTime& time, const OrbitState& state) const
{
    return toKepler(_meanOf(time, fromKepler(elementsFromState(state))));
}

ElementRates LagrangeOrbit::total() const
{
    ElementRates s;
    for (const ForceRates& f : m_rates) {
        s.semiMajorAxis += f.rates.semiMajorAxis;
        s.eccentricity += f.rates.eccentricity;
        s.inclination += f.rates.inclination;
        s.node += f.rates.node;
        s.perigee += f.rates.perigee;
        s.meanAnomaly += f.rates.meanAnomaly;
    }
    return s;
}

// ---- special orbits --------------------------------------------------------------------

ElementRates zonalRates(const OrbitElements& mean, int degree)
{
    const Vector6      x = fromKepler(mean);
    const Path         path = pathOf(x, pointsFor(mean.eccentricity, degree, false), 1);
    const GravityField field(degree, true, true, 0), point(0);
    Vector6            sum = Vector6::Zero();
    for (Eigen::Index i = 0; i < path.weight.size(); ++i) {
        Vector6 y = x;
        y[L] += path.ahead[static_cast<std::size_t>(i)];
        const Place           place = placeOf(y);
        const Eigen::Vector3d f     = field.acceleration(place.position) - point.acceleration(place.position);
        sum += path.weight[i] * (lagrangeMatrix(y) * (place.partials.transpose() * f));
    }
    return keplerRates(x, sum);
}

std::optional<double> sunSynchronousInclination(const OrbitElements& mean, int degree)
{
    if (degree < 2) return std::nullopt;
    const auto excess = [&](double inclination) {
        OrbitElements e = mean;
        e.inclination   = inclination;
        return zonalRates(e, degree).node - SUN_SYNCHRONOUS_RATE;
    };
    double low = 0.5 * PI, high = 178.0 * PI / 180.0;
    if (excess(high) < 0.0) return std::nullopt;
    constexpr double PRECISION = 1.0e-10;       // rad
    while (high - low > PRECISION) {
        const double middle = 0.5 * (low + high);
        (excess(middle) < 0.0 ? low : high) = middle;
    }
    return 0.5 * (low + high);
}

double criticalInclination() { return std::acos(1.0 / std::sqrt(5.0)); }

TrackRepetition trackRepetition(const OrbitElements& mean, const ElementRates& rates, int maxDays)
{
    if (maxDays < 1) throw DataException("trackRepetition: the longest cycle must be at least one day.");
    const double run = meanMotion(mean) + rates.meanAnomaly + rates.perigee;
    const double day = EARTH_ROTATION - rates.node;
    if (!(run > 0.0)) throw DataException("trackRepetition: the satellite does not go around the Earth.");

    TrackRepetition best;
    double          smallest = 1.0e9;
    for (int q = 1; q <= maxDays; ++q) {
        const int p = std::max(1, static_cast<int>(std::lround(run / day * q)));
        // The Earth turns further by this angle than q times until the p-th node.
        const double angle = 2.0 * PI * (p * day / run - q);
        constexpr double BETTER = 0.999;        // a multiple of the same cycle is not better
        if (!(std::abs(angle) < BETTER * smallest)) continue;
        smallest        = std::abs(angle);
        best.cycle      = {p, q};
        best.period     = 2.0 * PI * p / run;
        best.revolution = 2.0 * PI / run;
        best.shift      = -angle * EQUATOR;
        best.correction = -2.0 / 3.0 * mean.semiMajorAxis * (p * day / (q * run) - 1.0);
    }
    return best;
}

} // namespace loki::geodesy
