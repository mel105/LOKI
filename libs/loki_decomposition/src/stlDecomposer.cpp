#include <loki/decomposition/stlDecomposer.hpp>
#include <loki/core/exceptions.hpp>
#include <loki/core/logger.hpp>

#include <Eigen/Dense>

#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>
#include <vector>

using namespace loki;

namespace {

constexpr double NaN = std::numeric_limits<double>::quiet_NaN();

// Tricube kernel weight: K(u) = (1 - u^3)^3 for u in [0, 1].
double tricube(double u)
{
    const double uc = std::min(std::max(u, 0.0), 1.0);
    const double t  = 1.0 - uc * uc * uc;
    return t * t * t;
}

// Median of a copy of v (avoids modifying caller's data).
double medianCopy(std::vector<double> v)
{
    if (v.empty()) return 0.0;
    const std::size_t mid = v.size() / 2;
    std::nth_element(v.begin(), v.begin() + static_cast<std::ptrdiff_t>(mid), v.end());
    if (v.size() % 2 == 1) return v[mid];
    const double upper = v[mid];
    std::nth_element(v.begin(), v.begin() + static_cast<std::ptrdiff_t>(mid - 1), v.end());
    return 0.5 * (v[mid - 1] + upper);
}

} // anonymous namespace

// -----------------------------------------------------------------------------
//  StlDecomposer
// -----------------------------------------------------------------------------

StlDecomposer::StlDecomposer(Config cfg)
    : m_cfg{std::move(cfg)}
{}

// -----------------------------------------------------------------------------

DecompositionResult StlDecomposer::decompose(const TimeSeries& ts, int period) const
{
    if (period < 2) {
        throw ConfigException(
            "StlDecomposer::decompose: period must be >= 2, got "
            + std::to_string(period) + ".");
    }

    const int n = static_cast<int>(ts.size());
    if (n < 2 * period) {
        throw DataException(
            "StlDecomposer::decompose: series length " + std::to_string(n)
            + " must be at least 2 * period = " + std::to_string(2 * period) + ".");
    }

    // Check for NaN.
    for (int i = 0; i < n; ++i) {
        if (std::isnan(ts[static_cast<std::size_t>(i)].value)) {
            throw DataException(
                "StlDecomposer::decompose: input series contains NaN at index "
                + std::to_string(i) + ". Run GapFiller before decomposing.");
        }
    }

    // Copy values.
    std::vector<double> y(static_cast<std::size_t>(n));
    for (int i = 0; i < n; ++i) {
        y[static_cast<std::size_t>(i)] = ts[static_cast<std::size_t>(i)].value;
    }

    // Resolve auto bandwidths.
    const double sBw = (m_cfg.sBandwidth > 0.0)
        ? m_cfg.sBandwidth
        : std::min(1.0, 1.5 / static_cast<double>(period));

    const double tBw = (m_cfg.tBandwidth > 0.0)
        ? m_cfg.tBandwidth
        : std::min(1.0, 1.5 * static_cast<double>(period) / static_cast<double>(n));

    LOKI_INFO("STL bandwidths: s_bw=" + std::to_string(sBw)
              + ", t_bw=" + std::to_string(tBw));

    // Initialise trend to zero and robustness weights to 1.
    std::vector<double> trend   (static_cast<std::size_t>(n), 0.0);
    std::vector<double> seasonal(static_cast<std::size_t>(n), 0.0);
    std::vector<double> robWeights; // empty = all ones for first outer pass

    const int nOuter = std::max(m_cfg.nOuter, 0);
    const int totalOuter = nOuter + 1; // at least one pass (non-robust)

    for (int outerIt = 0; outerIt < totalOuter; ++outerIt) {

        // Inner loop.
        for (int innerIt = 0; innerIt < m_cfg.nInner; ++innerIt) {
            innerLoop(y, trend, period, sBw, tBw, robWeights, seasonal, trend);
        }

        // Update robustness weights for next outer iteration (skip on last pass).
        if (outerIt < totalOuter - 1) {
            std::vector<double> residual(static_cast<std::size_t>(n));
            for (int i = 0; i < n; ++i) {
                const std::size_t si = static_cast<std::size_t>(i);
                residual[si] = y[si] - trend[si] - seasonal[si];
            }
            robWeights = bisquareWeights(residual);
        }
    }

    // Final residual.
    std::vector<double> residual(static_cast<std::size_t>(n));
    for (int i = 0; i < n; ++i) {
        const std::size_t si = static_cast<std::size_t>(i);
        residual[si] = y[si] - trend[si] - seasonal[si];
    }

    DecompositionResult result;
    result.trend    = std::move(trend);
    result.seasonal = std::move(seasonal);
    result.residual = std::move(residual);
    result.method   = DecompositionMethod::STL;
    result.period   = period;
    return result;
}

// -----------------------------------------------------------------------------
//  Private: innerLoop
// -----------------------------------------------------------------------------

void StlDecomposer::innerLoop(const std::vector<double>& y,
                               const std::vector<double>& trendIn,
                               int period,
                               double sBw,
                               double tBw,
                               const std::vector<double>& robWeights,
                               std::vector<double>& seasonal,
                               std::vector<double>& trendOut) const
{
    const int n = static_cast<int>(y.size());

    // Step 1: detrend W = Y - T.
    std::vector<double> w(static_cast<std::size_t>(n));
    for (int i = 0; i < n; ++i) {
        w[static_cast<std::size_t>(i)] = y[static_cast<std::size_t>(i)]
                                        - trendIn[static_cast<std::size_t>(i)];
    }

    // Step 2: smooth each cycle-subseries with LOESS and extend it by one
    // value on each side -> C (length n + 2p). Extended index e = t + p.
    const int nExt = n + 2 * period;
    std::vector<double> cycle(static_cast<std::size_t>(nExt), 0.0);
    for (int s = 0; s < period; ++s) {
        std::vector<double> sub;
        std::vector<double> subRob;
        sub.reserve(static_cast<std::size_t>(n / period + 1));
        subRob.reserve(sub.capacity());

        for (int t = s; t < n; t += period) {
            sub.push_back(w[static_cast<std::size_t>(t)]);
            if (!robWeights.empty()) {
                subRob.push_back(robWeights[static_cast<std::size_t>(t)]);
            }
        }

        const int m = static_cast<int>(sub.size());
        const int q = std::max(m_cfg.sDegree + 1,
                               static_cast<int>(std::ceil(sBw * static_cast<double>(m))));

        // Positions -1 .. m in subseries units map to t = s + j * period.
        for (int j = -1; j <= m; ++j) {
            const int e = s + (j + 1) * period;
            cycle[static_cast<std::size_t>(e)] =
                loessAt(sub, static_cast<double>(j), q, m_cfg.sDegree, subRob);
        }
    }

    // Step 3: low-pass filter L = LOESS(MA(3, MA(p, MA(p, C)))). The three
    // complete-window averages shorten C from n + 2p back to exactly n.
    const std::vector<double> lp1 = maValid(cycle, period);
    const std::vector<double> lp2 = maValid(lp1, period);
    const std::vector<double> lp3 = maValid(lp2, 3);
    const std::vector<double> lowPass = loess(lp3, tBw, m_cfg.tDegree, robWeights);

    // Step 4: seasonal S = C - L on the original time axis.
    seasonal.resize(static_cast<std::size_t>(n));
    for (int i = 0; i < n; ++i) {
        seasonal[static_cast<std::size_t>(i)] =
            cycle[static_cast<std::size_t>(i + period)]
            - lowPass[static_cast<std::size_t>(i)];
    }

    // Step 5: deseasoned V = Y - S.
    std::vector<double> v(static_cast<std::size_t>(n));
    for (int i = 0; i < n; ++i) {
        v[static_cast<std::size_t>(i)] =
            y[static_cast<std::size_t>(i)] - seasonal[static_cast<std::size_t>(i)];
    }

    // Step 6: trend T = LOESS(V).
    trendOut = loess(v, tBw, m_cfg.tDegree, robWeights);
}

// -----------------------------------------------------------------------------
//  Private: loess
// -----------------------------------------------------------------------------

std::vector<double> StlDecomposer::loess(const std::vector<double>& y,
                                          double bandwidth,
                                          int degree,
                                          const std::vector<double>& robWeights) const
{
    if (degree != 1 && degree != 2) {
        throw ConfigException(
            "StlDecomposer::loess: degree must be 1 or 2, got "
            + std::to_string(degree) + ".");
    }
    if (bandwidth <= 0.0 || bandwidth > 1.0) {
        throw ConfigException(
            "StlDecomposer::loess: bandwidth must be in (0, 1], got "
            + std::to_string(bandwidth) + ".");
    }

    const int n = static_cast<int>(y.size());
    if (n == 0) return {};
    if (n == 1) return y;

    const int q = std::max(degree + 1,
                           static_cast<int>(std::ceil(bandwidth * static_cast<double>(n))));

    std::vector<double> smoothed(static_cast<std::size_t>(n), 0.0);
    for (int i = 0; i < n; ++i) {
        smoothed[static_cast<std::size_t>(i)] =
            loessAt(y, static_cast<double>(i), q, degree, robWeights);
    }
    return smoothed;
}

// -----------------------------------------------------------------------------
//  Private: loessAt
// -----------------------------------------------------------------------------

double StlDecomposer::loessAt(const std::vector<double>& y,
                              double xq,
                              int q,
                              int degree,
                              const std::vector<double>& robWeights)
{
    const int n = static_cast<int>(y.size());
    if (n == 1) return y.front();

    const int nCoef  = degree + 1;
    const bool hasRob = !robWeights.empty();
    const int centre = static_cast<int>(std::lround(std::clamp(xq, 0.0,
                                         static_cast<double>(n - 1))));

    // Weighted local fit over the k points nearest to xq. Sets ok = false
    // when every weight in the neighbourhood is zero.
    auto fit = [&](int k, int qEff, bool useRob, bool& ok) -> double {
        // The k nearest indices form a contiguous window [lo, lo + k - 1].
        int lo = std::clamp(centre - (k - 1) / 2, 0, n - k);
        while (lo > 0 && std::abs(xq - (lo - 1)) < std::abs(xq - (lo + k - 1))) --lo;
        while (lo + k < n && std::abs(xq - (lo + k)) < std::abs(xq - lo)) ++lo;
        const int hi = lo + k - 1;

        double maxDist = std::max(std::abs(xq - lo), std::abs(xq - hi));
        if (qEff > n) {
            // Cleveland et al. (1990): enlarge the radius when q exceeds n.
            maxDist += static_cast<double>(qEff - n) / 2.0;
        }

        Eigen::MatrixXd A(k, nCoef);
        Eigen::VectorXd wv(k);
        Eigen::VectorXd l(k);
        double sumW  = 0.0;
        double sumWy = 0.0;
        for (int s = 0; s < k; ++s) {
            const int    j  = lo + s;
            const double xj = static_cast<double>(j) - xq;
            const double u  = (maxDist < 1.0e-12) ? 0.0 : std::abs(xj) / maxDist;
            double wgt = tricube(u);
            if (useRob) {
                wgt *= robWeights[static_cast<std::size_t>(j)];
            }
            wv(s) = wgt;
            l(s)  = y[static_cast<std::size_t>(j)];
            A(s, 0) = 1.0;
            if (degree >= 1) A(s, 1) = xj;
            if (degree >= 2) A(s, 2) = xj * xj;
            sumW  += wgt;
            sumWy += wgt * l(s);
        }
        if (sumW <= std::numeric_limits<double>::min()) {
            ok = false;
            return 0.0;
        }
        ok = true;
        const Eigen::MatrixXd Aw  = wv.asDiagonal() * A;
        const Eigen::MatrixXd lhs = Aw.transpose() * A;
        const Eigen::FullPivLU<Eigen::MatrixXd> lu(lhs);
        if (lu.rank() < nCoef) {
            // Too few points with non-zero weight for this degree.
            return sumWy / sumW;
        }
        // Fitted value at xq is the constant term (xj = 0 at xq).
        return lu.solve(Aw.transpose() * l)(0);
    };

    bool ok = false;
    double value = fit(std::min(q, n), q, hasRob, ok);

    // Robustness weights can vanish in a small neighbourhood (an outlier
    // whose neighbours sit on the kernel edge). Widen the neighbourhood
    // instead of dropping the robustness weights, so the outlier stays
    // down-weighted.
    for (int qq = q + 2; !ok && hasRob && qq <= n + 2; qq += 2) {
        value = fit(std::min(qq, n), qq, true, ok);
    }
    if (!ok) {
        value = fit(std::min(q, n), q, false, ok);
    }
    if (!ok) {
        // Degenerate kernel (q == 1): nearest value.
        value = y[static_cast<std::size_t>(centre)];
    }
    return value;
}

// -----------------------------------------------------------------------------
//  Private: bisquareWeights
// -----------------------------------------------------------------------------

std::vector<double> StlDecomposer::bisquareWeights(const std::vector<double>& residual)
{
    const int n = static_cast<int>(residual.size());

    // Compute |R[t]|.
    std::vector<double> absRes(static_cast<std::size_t>(n));
    for (int i = 0; i < n; ++i) {
        absRes[static_cast<std::size_t>(i)] = std::abs(residual[static_cast<std::size_t>(i)]);
    }

    const double h = 6.0 * medianCopy(absRes);
    std::vector<double> weights(static_cast<std::size_t>(n), 1.0);

    if (h < std::numeric_limits<double>::epsilon() * 100.0) {
        // All residuals near zero -- return all-ones.
        return weights;
    }

    for (int i = 0; i < n; ++i) {
        const double u = absRes[static_cast<std::size_t>(i)] / h;
        if (u >= 1.0) {
            weights[static_cast<std::size_t>(i)] = 0.0;
        } else {
            const double t = 1.0 - u * u;
            weights[static_cast<std::size_t>(i)] = t * t;
        }
    }

    return weights;
}


// -----------------------------------------------------------------------------
//  Private: maValid
// -----------------------------------------------------------------------------

std::vector<double> StlDecomposer::maValid(const std::vector<double>& y, int width)
{
    const int n = static_cast<int>(y.size());
    if (width < 1 || width > n) {
        throw AlgorithmException(
            "StlDecomposer::maValid: width " + std::to_string(width)
            + " is outside [1, " + std::to_string(n) + "].");
    }

    std::vector<double> out(static_cast<std::size_t>(n - width + 1));
    double sum = 0.0;
    for (int i = 0; i < width; ++i) {
        sum += y[static_cast<std::size_t>(i)];
    }
    const double inv = 1.0 / static_cast<double>(width);
    out[0] = sum * inv;
    for (int i = width; i < n; ++i) {
        sum += y[static_cast<std::size_t>(i)] - y[static_cast<std::size_t>(i - width)];
        out[static_cast<std::size_t>(i - width + 1)] = sum * inv;
    }
    return out;
}
