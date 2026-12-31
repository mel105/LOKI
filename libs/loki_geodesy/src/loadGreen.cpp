#include <loki/geodesy/loadGreen.hpp>

#include <loki/core/exceptions.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <vector>

using namespace loki;

namespace loki::geodesy {

namespace {

constexpr double MIN_ANGLE        = 1.0e-8;     // [rad], 6 cm on the surface
constexpr int    NODES_PER_DECADE = 40;

// Gauss-Legendre rule with 5 points on [-1, 1].
constexpr std::array<double, 5> GAUSS_X{-0.906179845938664, -0.538469310105683, 0.0,
                                        0.538469310105683, 0.906179845938664};
constexpr std::array<double, 5> GAUSS_W{0.236926885056189, 0.478628670499366, 0.568888888888889,
                                        0.478628670499366, 0.236926885056189};

double chord(double angle) { return 2.0 * std::sin(0.5 * angle); }

/// Love numbers of all degrees minus their limits; n l is divided by n.
struct Rest {
    std::vector<double> h, l;
};

Rest restOf(const LoveTable& love)
{
    std::vector<double> x, h, nl;
    for (const LoadLove& r : love.rows) {
        if (r.degree < 1) continue;
        x.push_back(std::log(static_cast<double>(r.degree)));
        h.push_back(r.h);
        nl.push_back(r.nl);
    }
    const math::CubicSpline hs = math::CubicSpline::interpolate(x, h);
    const math::CubicSpline ls = math::CubicSpline::interpolate(x, nl);
    const int               last = love.rows.back().degree;
    Rest                    rest;
    rest.h.push_back(love.rows.front().degree == 0 ? love.rows.front().h - love.hLimit : -love.hLimit);
    rest.l.push_back(0.0);
    for (int n = 1; n <= last; ++n) {
        const double q = std::log(static_cast<double>(n));
        rest.h.push_back(hs.evaluate(q) - love.hLimit);
        rest.l.push_back((ls.evaluate(q) - love.nlLimit) / n);
    }
    return rest;
}

/// Sums of rest.h P_n and rest.l dP_n / d(angle).
LoadResponse sumRest(const Rest& rest, double angle)
{
    const double x = std::cos(angle), s = std::sin(angle);
    double       before = 1.0, p = x;           // P_0, P_1
    LoadResponse sum{rest.h[0], 0.0};
    for (std::size_t n = 1; n < rest.h.size(); ++n) {
        const double k = static_cast<double>(n);
        sum.vertical += rest.h[n] * p;
        // At the antipode the derivative is zero.
        if (s > MIN_ANGLE) sum.horizontal += rest.l[n] * k * (x * p - before) / s;
        const double next = ((2.0 * k + 1.0) * x * p - k * before) / (k + 1.0);
        before = p;
        p      = next;
    }
    return sum;
}

} // namespace

LoadGreen::LoadGreen(const LoveTable& love) : m_radius(love.radius), m_scale(love.radius / love.mass)
{
    if (love.rows.size() < 4 || !(love.radius > 0.0) || !(love.mass > 0.0)) {
        throw DataException("LoadGreen: the table of Love numbers is not complete.");
    }
    const Rest          rest  = restOf(love);
    const double        start = std::log(MIN_ANGLE), end = std::log(std::numbers::pi);
    const int           count = static_cast<int>(std::ceil((end - start) / std::numbers::ln10 * NODES_PER_DECADE));
    std::vector<double> x, vertical, horizontal;
    for (int i = 0; i <= count; ++i) {
        const double q     = i == count ? end : start + (end - start) * i / count;
        const double angle = std::exp(q), half = 0.5 * angle, s = std::sin(half);
        const LoadResponse sum = sumRest(rest, angle);
        x.push_back(q);
        // The sums of P_n and of dP_n / n are known (Farrell 1972).
        vertical.push_back(love.hLimit + sum.vertical * chord(angle));
        horizontal.push_back(-love.nlLimit * std::cos(half) * (1.0 + 2.0 * s) / (1.0 + s)
                             + sum.horizontal * chord(angle));
    }
    m_vertical   = math::CubicSpline::interpolate(x, vertical);
    m_horizontal = math::CubicSpline::interpolate(x, horizontal);

    // Point value times sin(angle) d(angle) = normalised value times cos(angle / 2) d(angle).
    std::vector<double> v, h;
    double              sumV = vertical.front() * MIN_ANGLE, sumH = horizontal.front() * MIN_ANGLE;
    for (std::size_t i = 0; i < x.size(); ++i) {
        if (i > 0) {
            const double middle = 0.5 * (x[i] + x[i - 1]), half = 0.5 * (x[i] - x[i - 1]);
            for (std::size_t k = 0; k < GAUSS_X.size(); ++k) {
                const double q = middle + half * GAUSS_X[k], angle = std::exp(q);
                const double w = GAUSS_W[k] * half * angle * std::cos(0.5 * angle);
                sumV += w * m_vertical->evaluate(q);
                sumH += w * m_horizontal->evaluate(q);
            }
        }
        const double c = chord(std::exp(x[i]));
        v.push_back(sumV / c);
        h.push_back(sumH / c);
    }
    m_sectorVertical   = math::CubicSpline::interpolate(x, v);
    m_sectorHorizontal = math::CubicSpline::interpolate(x, h);
}

LoadResponse LoadGreen::point(double angle) const
{
    if (!(angle > 0.0 && angle <= std::numbers::pi)) {
        throw DataException("LoadGreen: the distance from the load must be in (0, pi].");
    }
    const double q = std::log(std::max(angle, MIN_ANGLE)), f = m_scale / chord(angle);
    return {f * m_vertical->evaluate(q), f * m_horizontal->evaluate(q)};
}

LoadResponse LoadGreen::sector(double angle) const
{
    if (!(angle >= 0.0 && angle <= std::numbers::pi)) {
        throw DataException("LoadGreen: the radius of a sector must be in [0, pi].");
    }
    const double q = std::log(std::max(angle, MIN_ANGLE));
    const double f = m_scale * m_radius * m_radius * chord(angle);
    return {f * m_sectorVertical->evaluate(q), f * m_sectorHorizontal->evaluate(q)};
}

} // namespace loki::geodesy
