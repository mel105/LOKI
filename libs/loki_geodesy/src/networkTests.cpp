#include "networkTests.hpp"

#include <loki/stats/distributions.hpp>

#include <algorithm>
#include <cmath>
#include <limits>

using namespace loki;

namespace loki::geodesy {

namespace {

/// Chance that a chi-square test finds an error of the given non-centrality.
double powerOf(double lambda, double critical, int dimension)
{
    // Poisson mixture of central distributions; the terms are negligible far from the mean.
    const double half  = 0.5 * lambda;
    const int    terms = static_cast<int>(half + 12.0 * std::sqrt(half + 1.0)) + 10;
    double       missed = 0.0;
    for (int k = 0; k <= terms; ++k) {
        const double weight = std::exp(k * std::log(half) - half - std::lgamma(k + 1.0));
        missed += weight * stats::chi2Cdf(critical, dimension + 2.0 * k);
    }
    return 1.0 - missed;
}

} // namespace

double correctionPValue(double statistic, int dimension, double vTPv, int dof, bool aPosteriori)
{
    if (!aPosteriori) return 1.0 - stats::chi2Cdf(statistic, dimension);
    // The variance must come from the other measurements only.
    const double rest    = std::max(0.0, vTPv - statistic);
    const int    restDof = dof - dimension;
    if (restDof < 1) return std::numeric_limits<double>::quiet_NaN();
    if (!(statistic > 0.0)) return 1.0;
    // P(F(d, n) > x) = P(F(n, d) < 1 / x), without a loss of digits for a small one.
    return stats::fCdf(rest / restDof / (statistic / dimension), restDof, dimension);
}

double noncentrality(double significance, double power, int dimension)
{
    const double critical = stats::chi2Quantile(1.0 - significance, dimension);
    double       low      = 1.0e-6;
    double       high     = 1.0;
    while (powerOf(high, critical, dimension) < power) high *= 2.0;
    constexpr int STEPS = 60;
    for (int i = 0; i < STEPS; ++i) {
        const double middle = 0.5 * (low + high);
        (powerOf(middle, critical, dimension) < power ? low : high) = middle;
    }
    return high;
}

} // namespace loki::geodesy
