#include <loki/math/errorEllipse.hpp>

#include <loki/core/exceptions.hpp>
#include <loki/stats/distributions.hpp>

#include <algorithm>
#include <cmath>

using namespace loki;

namespace loki::math {

namespace {

constexpr double REL_TOL = 1.0e-9;     // rounding allowed below zero, relative to the trace

} // namespace

ErrorEllipse errorEllipse(const Eigen::Matrix2d& cov)
{
    const double sxx   = cov(0, 0);
    const double syy   = cov(1, 1);
    const double sxy   = 0.5 * (cov(0, 1) + cov(1, 0));
    const double mean  = 0.5 * (sxx + syy);
    const double delta = std::hypot(0.5 * (sxx - syy), sxy);
    const double lMin  = mean - delta;

    if (!cov.allFinite() || sxx < 0.0 || syy < 0.0 || lMin < -REL_TOL * mean) {
        throw DataException("errorEllipse: covariance matrix is not positive semi-definite.");
    }

    ErrorEllipse e;
    e.a        = std::sqrt(mean + delta);
    e.b        = std::sqrt(std::max(0.0, lMin));
    e.angleRad = 0.5 * std::atan2(2.0 * sxy, sxx - syy);
    return e;
}

double confidenceScale(double probability, int dimension)
{
    if (!(probability > 0.0 && probability < 1.0)) {
        throw ConfigException("confidenceScale: probability must be in (0, 1).");
    }
    if (dimension < 1) {
        throw ConfigException("confidenceScale: dimension must be >= 1.");
    }
    return std::sqrt(stats::chi2Quantile(probability, static_cast<double>(dimension)));
}

double helmertRadius(const Eigen::Matrix2d& cov, double angleRad) noexcept
{
    const double c = std::cos(angleRad);
    const double s = std::sin(angleRad);
    const double variance = cov(0, 0) * c * c + (cov(0, 1) + cov(1, 0)) * s * c
                          + cov(1, 1) * s * s;
    return std::sqrt(std::max(0.0, variance));
}

} // namespace loki::math
