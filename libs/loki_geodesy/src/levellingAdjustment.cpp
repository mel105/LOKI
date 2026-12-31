#include <loki/geodesy/levellingAdjustment.hpp>

#include <loki/core/exceptions.hpp>
#include <loki/math/graph.hpp>
#include <loki/math/lsq.hpp>
#include <loki/stats/distributions.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

using namespace loki;
using namespace loki::math;

namespace loki::geodesy {

namespace {

constexpr double NOT_A_NUMBER    = std::numeric_limits<double>::quiet_NaN();
constexpr double MIN_REDUNDANCY  = 1.0e-9;    // smaller means that nothing checks the value
constexpr double SAME_CORRECTION = 1.0e-6;    // 1 - correlation of values that cannot be separated

Eigen::Index idx(std::size_t i) { return static_cast<Eigen::Index>(i); }

/// Measured value of the adjustment: a height difference, or a known height (without `from`).
struct Row {
    std::optional<std::size_t> from;
    std::size_t                to;
    double                     value;
    double                     sigma;
};

void checkInput(const std::vector<LevellingPoint>&       points,
                const std::vector<LevellingObservation>& observations)
{
    for (const LevellingPoint& p : points) {
        if (p.height && !(std::isfinite(*p.height) && p.sigma >= 0.0 && std::isfinite(p.sigma))) {
            throw DataException("Point '" + p.id + "': wrong height or its accuracy.");
        }
    }
    for (std::size_t i = 0; i < observations.size(); ++i) {
        const LevellingObservation& o = observations[i];
        const std::string           name = "Measurement " + std::to_string(i + 1);
        if (o.from >= points.size() || o.to >= points.size()) {
            throw DataException(name + " has a point that does not exist.");
        }
        if (o.from == o.to) {
            throw DataException(name + " starts and ends in point '" + points[o.from].id + "'.");
        }
        if (!std::isfinite(o.difference) || !(o.sigma > 0.0) || !std::isfinite(o.sigma)) {
            throw DataException(name + " (" + points[o.from].id + " - " + points[o.to].id
                                + "): the accuracy must be positive.");
        }
    }
}

/// Graph of the measurements that are used; the length is the variance, which adds up.
struct Graph {
    std::vector<GraphEdge>   edges;
    std::vector<std::size_t> observation;      // of every edge
};

Graph graphOf(const std::vector<LevellingObservation>& observations, const std::vector<bool>& used)
{
    Graph g;
    for (std::size_t i = 0; i < observations.size(); ++i) {
        if (!used[i]) continue;
        const LevellingObservation& o = observations[i];
        g.edges.push_back({o.from, o.to, o.sigma * o.sigma});
        g.observation.push_back(i);
    }
    return g;
}

LevellingClosure closureOf(const Route& route, const Graph& g, bool isLoop,
                           const std::vector<LevellingPoint>&       points,
                           const std::vector<LevellingObservation>& observations)
{
    LevellingClosure c{};
    c.isLoop = isLoop;
    double variance = 0.0;
    for (const RouteStep& s : route) {
        const LevellingObservation& o = observations[g.observation[s.edge]];
        c.steps.push_back({g.observation[s.edge], s.forward});
        c.closure += s.forward ? o.difference : -o.difference;
        variance  += o.sigma * o.sigma;
    }
    const auto& first = observations[c.steps.front().observation];
    const auto& last  = observations[c.steps.back().observation];
    c.start = c.steps.front().forward ? first.from : first.to;
    c.end   = c.steps.back().forward ? last.to : last.from;
    if (!isLoop) {
        const LevellingPoint& a = points[c.start];
        const LevellingPoint& b = points[c.end];
        c.closure -= *b.height - *a.height;
        variance  += a.sigma * a.sigma + b.sigma * b.sigma;
    }
    c.sigma = std::sqrt(variance);
    return c;
}

std::vector<LevellingClosure> closuresOf(const std::vector<LevellingPoint>&       points,
                                         const std::vector<LevellingObservation>& observations,
                                         const std::vector<bool>&                 used,
                                         const std::vector<bool>&                 isKnown)
{
    const Graph                   g = graphOf(observations, used);
    std::vector<LevellingClosure> out;
    for (const Route& r : shortestLoops(points.size(), g.edges)) {
        out.push_back(closureOf(r, g, true, points, observations));
    }

    // The shortest lines that connect all known heights of one part of the network.
    struct Line {
        double      length;
        std::size_t a;
        std::size_t b;
    };
    std::vector<std::size_t>    known;
    std::vector<ShortestRoutes> routes;
    std::vector<Line>           lines;
    for (std::size_t p = 0; p < points.size(); ++p) {
        if (!isKnown[p]) continue;
        known.push_back(p);
        routes.emplace_back(points.size(), g.edges, p);
        for (std::size_t k = 0; k + 1 < known.size(); ++k) {
            const double d = routes[k].distance(p);
            if (std::isfinite(d)) lines.push_back({d, k, known.size() - 1});
        }
    }
    std::stable_sort(lines.begin(), lines.end(),
                     [](const Line& x, const Line& y) { return x.length < y.length; });
    std::vector<std::size_t> part(known.size());
    for (std::size_t k = 0; k < part.size(); ++k) part[k] = k;
    for (const Line& l : lines) {
        if (part[l.a] == part[l.b]) continue;
        std::replace(part.begin(), part.end(), std::size_t{part[l.b]}, std::size_t{part[l.a]});
        out.push_back(closureOf(routes[l.a].route(known[l.b]), g, false, points, observations));
    }
    return out;
}

/// Heights along the measurements from the known ones; used as approximate or as final heights.
Eigen::VectorXd walk(const std::vector<LevellingPoint>&       points,
                     const std::vector<LevellingObservation>& observations,
                     const std::vector<bool>& used, const std::vector<bool>& isKnown,
                     const Eigen::VectorXd& known, const Eigen::VectorXd& differences)
{
    const Graph     g = graphOf(observations, used);
    const auto      component = connectedComponents(points.size(), g.edges);
    Eigen::VectorXd out       = Eigen::VectorXd::Constant(idx(points.size()), NOT_A_NUMBER);
    std::vector<bool> done(points.size(), false);       // components
    for (std::size_t p = 0; p < points.size(); ++p) {
        if (!isKnown[p] || done[component[p]]) continue;
        done[component[p]] = true;
        const ShortestRoutes routes(points.size(), g.edges, p);
        for (std::size_t q = 0; q < points.size(); ++q) {
            if (component[q] != component[p]) continue;
            double h = known(idx(p));
            for (const RouteStep& s : routes.route(q)) {
                const double d = differences(idx(g.observation[s.edge]));
                h += s.forward ? d : -d;
            }
            out(idx(q)) = h;
        }
    }
    return out;
}

/// The network with some of the values left out.
struct Network {
    const std::vector<LevellingPoint>&       points;
    const std::vector<LevellingObservation>& observations;
    std::vector<bool>                        used;       // observations
    std::vector<bool>                        isKnown;    // points with a height that is used
};

[[nodiscard]] bool isFixed(const LevellingPoint& p) { return p.height && !(p.sigma > 0.0); }

void requireDatum(const Network& n)
{
    const Graph       g         = graphOf(n.observations, n.used);
    const auto        component = connectedComponents(n.points.size(), g.edges);
    std::vector<bool> known(n.points.size(), false);
    for (std::size_t p = 0; p < n.points.size(); ++p) {
        if (n.isKnown[p]) known[component[p]] = true;
    }
    for (std::size_t p = 0; p < n.points.size(); ++p) {
        if (!known[component[p]]) {
            throw DataException("Point '" + n.points[p].id + "' is not connected by measurements "
                                "with any point of known height.");
        }
    }
}

/**
 * Adjustment by conditions: B * (l + v) = known differences, v = -Q B' (B Q B')^-1 * closures.
 * The measured values are in the order: observations, then the points with a known height.
 */
LevellingComparison compareWithConditions(const Network& n, const LevellingEstimate& e,
                                          const Eigen::VectorXd& corrections,
                                          const Eigen::VectorXd& cofactors)
{
    const std::size_t   m = n.observations.size();
    const std::size_t   count = m + n.points.size();
    LevellingComparison out;
    Eigen::VectorXd     variance = Eigen::VectorXd::Zero(idx(count));
    for (std::size_t i = 0; i < m; ++i) {
        if (n.used[i]) variance(idx(i)) = std::pow(n.observations[i].sigma, 2);
    }
    for (std::size_t p = 0; p < n.points.size(); ++p) {
        if (n.isKnown[p]) variance(idx(m + p)) = std::pow(n.points[p].sigma, 2);
    }

    const auto closures = closuresOf(n.points, n.observations, n.used, n.isKnown);
    out.conditions      = closures.size();
    Eigen::VectorXd v       = Eigen::VectorXd::Zero(idx(count));
    Eigen::VectorXd reduced = variance;         // cofactors of the adjusted values
    if (!closures.empty()) {
        Eigen::MatrixXd b = Eigen::MatrixXd::Zero(idx(closures.size()), idx(count));
        Eigen::VectorXd w(idx(closures.size()));
        for (std::size_t k = 0; k < closures.size(); ++k) {
            const LevellingClosure& c = closures[k];
            const double            scale = 1.0 / c.sigma;
            w(idx(k)) = c.closure * scale;
            for (const LevellingStep& s : c.steps) {
                b(idx(k), idx(s.observation)) = s.forward ? scale : -scale;
            }
            if (!c.isLoop) {
                b(idx(k), idx(m + c.start)) = scale;
                b(idx(k), idx(m + c.end))   = -scale;
            }
        }
        const Eigen::MatrixXd             qb = variance.asDiagonal() * b.transpose();
        const Eigen::LDLT<Eigen::MatrixXd> normal(b * qb);
        v = -qb * normal.solve(w);
        reduced -= (qb.array() * normal.solve(qb.transpose()).transpose().array())
                       .rowwise().sum().matrix();
    }

    Eigen::VectorXd known       = Eigen::VectorXd::Zero(idx(n.points.size()));
    Eigen::VectorXd differences(idx(m));
    for (std::size_t p = 0; p < n.points.size(); ++p) {
        if (n.isKnown[p]) known(idx(p)) = *n.points[p].height + v(idx(m + p));
    }
    for (std::size_t i = 0; i < m; ++i) {
        differences(idx(i)) = n.observations[i].difference + v(idx(i));
    }
    const Eigen::VectorXd heights =
        walk(n.points, n.observations, n.used, n.isKnown, known, differences);
    out.height     = (heights - e.heights).cwiseAbs().maxCoeff();
    out.correction = (v - corrections).cwiseAbs().maxCoeff();
    const auto sigma = [&e](const Eigen::VectorXd& q) {
        return Eigen::VectorXd((e.varianceFactor * q.cwiseMax(0.0)).cwiseSqrt());
    };
    out.sigma = (sigma(reduced) - sigma(cofactors)).cwiseAbs().maxCoeff();
    return out;
}

/// Values that can be tested and the covariance of their normalised corrections.
struct Tests {
    std::vector<LevellingResidual*> values;
    Eigen::MatrixXd                 correlation;
};

/// Test of every value and groups of those that cannot be told apart.
void testValues(const Tests& t, const LevellingEstimate& e, double vTPv,
                const LevellingSettings& settings)
{
    for (LevellingResidual* r : t.values) {
        r->pValue = NOT_A_NUMBER;
        r->grossError = NOT_A_NUMBER;
        if (!(r->redundancy > MIN_REDUNDANCY)) continue;
        r->grossError  = -r->correction / r->redundancy;
        const double w = r->statistic * r->statistic;
        if (!settings.scaleBySigma0) {
            r->pValue = 1.0 - stats::chi2Cdf(w, 1.0);
        } else {
            // The variance must come from the other measurements only.
            const double rest = std::max(0.0, vTPv - w);
            const int    dof  = e.dof - 1;
            if (dof < 1) continue;
            // P(F(1, n) > x) = P(F(n, 1) < 1 / x), without a loss of digits for a small one.
            r->pValue = w > 0.0 ? stats::fCdf(rest / dof / w, dof, 1.0) : 1.0;
        }
        r->suspicious = r->pValue < settings.significance;
    }
    std::size_t groups = 0;
    for (std::size_t i = 0; i < t.values.size(); ++i) {
        if (!t.values[i]->suspicious || t.values[i]->group != 0) continue;
        for (std::size_t k = i + 1; k < t.values.size(); ++k) {
            // The p-values are equal up to rounding, the other one may be just above the limit.
            if (!(std::abs(t.correlation(idx(i), idx(k))) > 1.0 - SAME_CORRECTION)) continue;
            if (t.values[i]->group == 0) t.values[i]->group = ++groups;
            t.values[k]->group      = t.values[i]->group;
            t.values[k]->suspicious = true;
        }
    }
}

LevellingEstimate adjustOnce(const Network& n, const LevellingSettings& settings)
{
    requireDatum(n);
    const std::size_t         pointCount = n.points.size();
    std::vector<Eigen::Index> column(pointCount, -1);
    LevellingEstimate         e;
    for (std::size_t p = 0; p < pointCount; ++p) {
        if (!isFixed(n.points[p])) column[p] = idx(e.unknowns++);
    }
    if (e.unknowns == 0) {
        throw DataException("All points have a fixed height, there is nothing to compute.");
    }

    // Approximate heights keep the digits of the small corrections.
    Eigen::VectorXd known    = Eigen::VectorXd::Zero(idx(pointCount));
    Eigen::VectorXd measured(idx(n.observations.size()));
    for (std::size_t p = 0; p < pointCount; ++p) {
        if (n.points[p].height) known(idx(p)) = *n.points[p].height;
    }
    for (std::size_t i = 0; i < n.observations.size(); ++i) {
        measured(idx(i)) = n.observations[i].difference;
    }
    Eigen::VectorXd approximate =
        walk(n.points, n.observations, n.used, n.isKnown, known, measured);
    for (std::size_t p = 0; p < pointCount; ++p) {
        if (isFixed(n.points[p])) approximate(idx(p)) = known(idx(p));
    }

    e.observations.resize(n.observations.size());
    e.benchmarks.resize(pointCount);
    std::vector<Row>                all;
    std::vector<LevellingResidual*> results;
    std::vector<std::size_t>        place;        // in the vector of the conditions
    for (std::size_t i = 0; i < n.observations.size(); ++i) {
        const LevellingObservation& o = n.observations[i];
        e.observations[i].used        = n.used[i];
        all.push_back({o.from, o.to, o.difference, o.sigma});
        results.push_back(&e.observations[i]);
        place.push_back(i);
    }
    for (std::size_t p = 0; p < pointCount; ++p) {
        const LevellingPoint& point = n.points[p];
        if (!point.height || isFixed(point)) continue;
        e.benchmarks[p].emplace();
        e.benchmarks[p]->used = n.isKnown[p];
        all.push_back({std::nullopt, p, *point.height, point.sigma});
        results.push_back(&*e.benchmarks[p]);
        place.push_back(n.observations.size() + p);
    }

    // Equations of all values divided by their sigma; those left out are only predicted.
    const auto      unknowns = idx(e.unknowns);
    Eigen::MatrixXd design   = Eigen::MatrixXd::Zero(idx(all.size()), unknowns);
    Eigen::VectorXd reduced(idx(all.size()));
    std::vector<Eigen::Index> usedRows;
    for (std::size_t i = 0; i < all.size(); ++i) {
        const Row&         r   = all[i];
        const Eigen::Index row = idx(i);
        if (column[r.to] >= 0) design(row, column[r.to]) = 1.0 / r.sigma;
        if (r.from && column[*r.from] >= 0) design(row, column[*r.from]) = -1.0 / r.sigma;
        const double computed =
            approximate(idx(r.to)) - (r.from ? approximate(idx(*r.from)) : 0.0);
        reduced(row) = (r.value - computed) / r.sigma;
        if (results[i]->used) usedRows.push_back(row);
    }
    const Eigen::MatrixXd usedDesign  = design(usedRows, Eigen::all);
    const Eigen::VectorXd usedReduced = reduced(usedRows);
    const LsqResult       lsq         = LsqSolver::solve(usedDesign, usedReduced);

    e.dof          = lsq.dof;
    e.sigma0       = e.dof > 0 ? lsq.sigma0 : NOT_A_NUMBER;
    e.globalPValue = NOT_A_NUMBER;
    if (e.dof > 0) {
        const double lower = stats::chi2Cdf(lsq.vTPv, e.dof);
        e.globalPValue     = 2.0 * std::min(lower, 1.0 - lower);
        if (settings.scaleBySigma0) e.varianceFactor = lsq.sigma0 * lsq.sigma0;
    }
    e.heights    = approximate;
    e.covariance = Eigen::MatrixXd::Zero(idx(pointCount), idx(pointCount));
    for (std::size_t p = 0; p < pointCount; ++p) {
        if (column[p] < 0) continue;
        e.heights(idx(p)) += lsq.coefficients(column[p]);
        for (std::size_t q = 0; q < pointCount; ++q) {
            if (column[q] < 0) continue;
            e.covariance(idx(p), idx(q)) = e.varianceFactor * lsq.cofactorX(column[p], column[q]);
        }
    }

    const Eigen::VectorXd v = design * lsq.coefficients - reduced;
    const Eigen::MatrixXd half = design * lsq.cofactorX;
    const std::size_t     total = n.observations.size() + pointCount;
    Eigen::VectorXd       corrections = Eigen::VectorXd::Zero(idx(total));
    Eigen::VectorXd       cofactors   = Eigen::VectorXd::Zero(idx(total));
    Tests                 tests;
    std::vector<Eigen::Index> testedRows;
    for (std::size_t i = 0; i < all.size(); ++i) {
        LevellingResidual& r       = *results[i];
        const Eigen::Index row     = idx(i);
        const double       sigma   = all[i].sigma;
        const double       leverage = half.row(row).dot(design.row(row));
        // Relative variance of the correction; the value left out does not affect the result.
        const double relative = r.used ? std::max(0.0, 1.0 - leverage) : 1.0 + leverage;
        r.correction      = v(row) * sigma;
        r.redundancy      = r.used ? relative : 1.0;
        r.sigmaCorrection = sigma * std::sqrt(e.varianceFactor * relative);
        r.sigmaAdjusted   = sigma * std::sqrt(e.varianceFactor * std::max(0.0, leverage));
        r.statistic       = relative > MIN_REDUNDANCY ? v(row) / std::sqrt(relative) : NOT_A_NUMBER;
        r.pValue          = NOT_A_NUMBER;
        r.grossError      = NOT_A_NUMBER;
        if (!r.used) {
            r.grossError = -r.correction;
            continue;
        }
        corrections(idx(place[i])) = r.correction;
        cofactors(idx(place[i]))   = sigma * sigma * leverage;
        tests.values.push_back(&r);
        testedRows.push_back(row);
    }
    const Eigen::MatrixXd tested = design(testedRows, Eigen::all);
    Eigen::MatrixXd       q      = -tested * lsq.cofactorX * tested.transpose();
    q.diagonal().array() += 1.0;
    Eigen::VectorXd scale(q.rows());
    for (Eigen::Index i = 0; i < q.rows(); ++i) {
        scale(i) = q(i, i) > MIN_REDUNDANCY ? 1.0 / std::sqrt(q(i, i)) : 0.0;
    }
    tests.correlation = scale.asDiagonal() * q * scale.asDiagonal();
    testValues(tests, e, lsq.vTPv, settings);

    e.comparison = compareWithConditions(n, e, corrections, cofactors);
    return e;
}

} // namespace

std::vector<LevellingClosure>
levellingClosures(const std::vector<LevellingPoint>&       points,
                  const std::vector<LevellingObservation>& observations)
{
    checkInput(points, observations);
    std::vector<bool> isKnown(points.size());
    for (std::size_t p = 0; p < points.size(); ++p) isKnown[p] = points[p].height.has_value();
    return closuresOf(points, observations, std::vector<bool>(observations.size(), true), isKnown);
}

LevellingEstimate adjustLevelling(const std::vector<LevellingPoint>&       points,
                                  const std::vector<LevellingObservation>& observations,
                                  const LevellingSettings&                 settings)
{
    checkInput(points, observations);
    if (observations.empty()) throw DataException("The network has no measurements.");
    Network n{points, observations, std::vector<bool>(observations.size(), true),
              std::vector<bool>(points.size())};
    for (std::size_t p = 0; p < points.size(); ++p) n.isKnown[p] = points[p].height.has_value();

    for (;;) {
        LevellingEstimate e = adjustOnce(n, settings);
        if (!settings.removeOutliers) return e;
        // Only the worst value is left out: its error spoils the corrections of the others.
        double      worst      = 0.0;
        std::size_t worstPlace = 0;
        const auto  consider   = [&](const LevellingResidual& r, std::size_t place) {
            if (!r.used || !r.suspicious || !(std::abs(r.statistic) > worst)) return;
            worst      = std::abs(r.statistic);
            worstPlace = place;
        };
        for (std::size_t i = 0; i < observations.size(); ++i) consider(e.observations[i], i);
        for (std::size_t p = 0; p < points.size(); ++p) {
            if (e.benchmarks[p]) consider(*e.benchmarks[p], observations.size() + p);
        }
        if (!(worst > 0.0)) return e;
        const bool isObservation = worstPlace < observations.size();
        const LevellingResidual& r = isObservation
                                         ? e.observations[worstPlace]
                                         : *e.benchmarks[worstPlace - observations.size()];
        // The choice within a group would be a guess, and it changes the heights.
        if (r.group != 0) return e;
        if (isObservation) n.used[worstPlace] = false;
        else n.isKnown[worstPlace - observations.size()] = false;
    }
}

} // namespace loki::geodesy
