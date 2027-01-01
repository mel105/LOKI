#include <loki/geodesy/gravityField.hpp>

#include "egm2008Table.hpp"

#include <loki/core/exceptions.hpp>

#include <algorithm>
#include <array>
#include <cmath>

using namespace loki;

namespace loki::geodesy {

namespace {

static_assert(GravityField::MAX_DEGREE == EGM2008_DEGREE);

/// Factor of a fully normalised coefficient.
double normalization(int n, int m)
{
    double ratio = 1.0;                 // (n - m)! / (n + m)!
    for (int k = n - m + 1; k <= n + m; ++k) ratio /= k;
    return std::sqrt((m == 0 ? 1.0 : 2.0) * (2.0 * n + 1.0) * ratio);
}

} // namespace

GravityField::GravityField(int degree, bool flattening, bool others, int orderStep) : m_degree(degree)
{
    if (degree < 0 || degree > MAX_DEGREE) throw DataException("The degree of the gravity field must be 0 - 20.");
    if (orderStep < 0) throw DataException("The step of the orders of the gravity field must not be negative.");
    m_c.assign(_at(degree + 1, 0), 0.0);
    m_s.assign(m_c.size(), 0.0);
    m_c[0] = 1.0;
    for (const GravityTerm& t : EGM2008_TERMS) {
        const bool j2 = t.n == 2 && t.m == 0;
        if (t.n > degree || !(j2 ? flattening : others)) continue;
        if (orderStep == 0 ? t.m != 0 : t.m % orderStep != 0) continue;
        m_order              = std::max(m_order, t.m);
        m_c[_at(t.n, t.m)] = t.c * normalization(t.n, t.m);
        m_s[_at(t.n, t.m)] = t.s * normalization(t.n, t.m);
    }
}

// Recurrences of Cunningham (1970): V and W are the solid harmonics (R/r)^(n+1) P_nm cos, sin.
Eigen::Vector3d GravityField::acceleration(const Eigen::Vector3d& position) const
{
    const double r2 = position.squaredNorm();
    if (m_degree == 0) return -EGM2008_GM / (r2 * std::sqrt(r2)) * position;

    constexpr std::size_t SIZE = static_cast<std::size_t>((MAX_DEGREE + 2) * (MAX_DEGREE + 3) / 2);
    std::array<double, SIZE> V, W;
    const double R   = EGM2008_RADIUS;
    const double rho = R * R / r2;
    const double x   = R * position.x() / r2, y = R * position.y() / r2, z = R * position.z() / r2;
    V[0] = R / std::sqrt(r2);
    W[0] = 0.0;
    for (int m = 0; m <= m_order + 1; ++m) {
        if (m > 0) {
            const std::size_t before = _at(m - 1, m - 1);
            V[_at(m, m)] = (2 * m - 1) * (x * V[before] - y * W[before]);
            W[_at(m, m)] = (2 * m - 1) * (x * W[before] + y * V[before]);
        }
        for (int n = m + 1; n <= m_degree + 1; ++n) {
            const double a = (2.0 * n - 1.0) / (n - m);
            const double b = n - 2 >= m ? (n + m - 1.0) / (n - m) * rho : 0.0;
            const auto   next = [&](std::array<double, SIZE>& A) {
                A[_at(n, m)] = a * z * A[_at(n - 1, m)] - (b != 0.0 ? b * A[_at(n - 2, m)] : 0.0);
            };
            next(V);
            next(W);
        }
    }

    Eigen::Vector3d sum = Eigen::Vector3d::Zero();
    for (int n = 0; n <= m_degree; ++n) {
        for (int m = 0; m <= std::min(n, m_order); ++m) {
            const double c = m_c[_at(n, m)], s = m_s[_at(n, m)];
            if (c == 0.0 && s == 0.0) continue;
            if (m == 0) {
                sum.x() -= c * V[_at(n + 1, 1)];
                sum.y() -= c * W[_at(n + 1, 1)];
                sum.z() -= (n + 1) * c * V[_at(n + 1, 0)];
                continue;
            }
            const std::size_t up = _at(n + 1, m + 1), down = _at(n + 1, m - 1), same = _at(n + 1, m);
            const double      f  = (n - m + 1.0) * (n - m + 2.0);
            sum.x() += 0.5 * (-c * V[up] - s * W[up] + f * (c * V[down] + s * W[down]));
            sum.y() += 0.5 * (-c * W[up] + s * V[up] + f * (-c * W[down] + s * V[down]));
            sum.z() -= (n - m + 1.0) * (c * V[same] + s * W[same]);
        }
    }
    return EGM2008_GM / (R * R) * sum;
}

} // namespace loki::geodesy
