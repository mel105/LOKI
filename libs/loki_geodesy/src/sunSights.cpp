#include <loki/geodesy/sunSights.hpp>

#include "networkTests.hpp"

#include <loki/core/exceptions.hpp>
#include <loki/geodesy/geodesicLine.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>

using namespace loki;

namespace loki::geodesy {

namespace {

constexpr double PI     = std::numbers::pi;
constexpr double TWO_PI = 2.0 * PI;
constexpr double TO_DEG = 180.0 / PI;
constexpr double NONE   = std::numeric_limits<double>::quiet_NaN();
constexpr double DERIVATIVE_TIME = 5.0;         // s
constexpr double LOWEST_SIGHT    = -1.0 / TO_DEG;

/// Adjustment of l = A x with a full covariance; rows can be left out.
struct Solution {
    Eigen::VectorXd x, residual;            // residual: adjusted minus measured, of all rows
    Eigen::MatrixXd covariance, gain;       // x = gain * l of the used rows
    Eigen::VectorXd statistic, redundancy;  // of the used rows, v' Qv^-1 v of a single one
    double          vTPv{0.0};
    bool            singular{false};
};

std::vector<Eigen::Index> usedRows(const std::vector<bool>& used)
{
    std::vector<Eigen::Index> rows;
    for (std::size_t i = 0; i < used.size(); ++i) {
        if (used[i]) rows.push_back(static_cast<Eigen::Index>(i));
    }
    return rows;
}

Solution solve(const Eigen::MatrixXd& A, const Eigen::VectorXd& l, const Eigen::MatrixXd& sigma,
               const std::vector<Eigen::Index>& rows)
{
    constexpr double       RANK = 1.0e-10;
    const Eigen::MatrixXd  a = A(rows, Eigen::all), q = sigma(rows, rows);
    const Eigen::VectorXd  b = l(rows);
    const Eigen::LDLT<Eigen::MatrixXd> ldlt(q);
    const Eigen::MatrixXd  p = ldlt.solve(Eigen::MatrixXd::Identity(q.rows(), q.cols()));
    // Columns of the same size, the rank is then a pure number.
    const Eigen::MatrixXd  n     = a.transpose() * p * a;
    const Eigen::VectorXd  scale = n.diagonal().cwiseMax(std::numeric_limits<double>::min()).cwiseSqrt().cwiseInverse();
    const Eigen::SelfAdjointEigenSolver<Eigen::MatrixXd> eigen(scale.asDiagonal() * n * scale.asDiagonal());
    Solution s;
    if (!(eigen.eigenvalues()[0] > RANK)) {
        s.singular = true;
        return s;
    }
    s.covariance = scale.asDiagonal() * eigen.eigenvectors() * eigen.eigenvalues().cwiseInverse().asDiagonal()
                 * eigen.eigenvectors().transpose() * scale.asDiagonal();
    s.gain     = s.covariance * a.transpose() * p;
    s.x        = s.gain * b;
    s.residual = A * s.x - l;
    const Eigen::VectorXd v  = s.residual(rows);
    const Eigen::VectorXd pv = p * v;
    const Eigen::MatrixXd r  = p - p * a * s.gain;          // P Qv P
    s.vTPv       = std::max(0.0, v.dot(pv));
    s.statistic  = Eigen::VectorXd::Constant(v.size(), NONE);
    s.redundancy = (r * q).diagonal();
    for (Eigen::Index i = 0; i < v.size(); ++i) {
        if (r(i, i) > MIN_REDUNDANCY * p(i, i)) s.statistic[i] = pv[i] * pv[i] / r(i, i);
    }
    return s;
}

/// Leaves out the worst sight while the tests find a gross error.
class Adjustment {
public:
    Adjustment(std::size_t count, double significance) : m_used(count, true), m_significance(significance) {}

    /// Solves until no gross error is found; the model may depend on the estimated place.
    template <typename Solver>
    Solution run(const Solver& solver, Eigen::Index unknowns)
    {
        constexpr double MAX_LEFT_OUT = 1.0 / 3.0;
        const double     count        = static_cast<double>(m_used.size());
        for (std::size_t out = 0;; ++out) {
            const std::vector<Eigen::Index> rows = usedRows(m_used);
            Solution                        s    = solver(rows);
            if (s.singular) return s;
            const int dof = static_cast<int>(static_cast<Eigen::Index>(rows.size()) - unknowns);
            double       smallest = 1.0;
            Eigen::Index worst    = -1;
            for (std::size_t k = 0; k < rows.size(); ++k) {
                const double t = s.statistic[static_cast<Eigen::Index>(k)];
                if (std::isnan(t)) continue;
                const double p = correctionPValue(t, 1, s.vTPv, dof, false);
                if (p < smallest) {
                    smallest = p;
                    worst    = rows[k];
                }
            }
            // With one redundant sight an error is found, but not its place.
            const bool more = dof >= 2 && static_cast<double>(out + 1) <= MAX_LEFT_OUT * count;
            // The worst of n sights is tested, so each one at the level / n.
            if (worst < 0 || smallest >= m_significance / static_cast<double>(rows.size()) || !more) return s;
            m_used[static_cast<std::size_t>(worst)] = false;
        }
    }

    /// Fills the results common to both tasks and returns the factor of the covariance.
    void report(const Solution& s, const Eigen::MatrixXd& sigma, Eigen::Index unknowns, SightAdjustment& out) const
    {
        const std::vector<Eigen::Index> rows = usedRows(m_used);
        out.dof  = static_cast<int>(static_cast<Eigen::Index>(rows.size()) - unknowns);
        out.vTPv = s.vTPv;
        for (std::size_t i = 0; i < m_used.size(); ++i) {
            SightResidual& r = out.sights[i];
            const auto     k = static_cast<Eigen::Index>(i);
            r.used       = m_used[i];
            r.correction = s.residual[k];
            r.sigma      = std::sqrt(sigma(k, k));
            r.pValue     = NONE;
        }
        for (std::size_t k = 0; k < rows.size(); ++k) {
            const double t = s.statistic[static_cast<Eigen::Index>(k)];
            if (!std::isnan(t)) {
                out.sights[static_cast<std::size_t>(rows[k])].pValue = correctionPValue(t, 1, s.vTPv, out.dof, false);
            }
        }
        if (out.dof < 1) {
            out.pValue = NONE;
            return;
        }
        out.pValue = correctionPValue(s.vTPv, out.dof, s.vTPv, out.dof, false);
        if (out.pValue < m_significance) out.varianceFactor = std::max(1.0, s.vTPv / out.dof);
    }

    [[nodiscard]] const std::vector<bool>& used() const { return m_used; }

private:
    std::vector<bool> m_used;
    double            m_significance;
};

bool bothFaces(const std::vector<SunSight>& sights)
{
    const auto second = [](const SunSight& s) { return s.face == 2; };
    return std::any_of(sights.begin(), sights.end(), second) && !std::all_of(sights.begin(), sights.end(), second);
}

double sign(const SunSight& s) { return s.face == 2 ? -1.0 : 1.0; }

SunEphemeris ephemerisOf(const std::vector<SunSight>& sights)
{
    const auto [first, last] = std::minmax_element(sights.begin(), sights.end(),
        [](const SunSight& a, const SunSight& b) { return b.time.secondsSince(a.time) > 0.0; });
    return {first->time, last->time};
}

void requireSights(const std::vector<SunSight>& sights, std::size_t least)
{
    if (sights.size() < least) {
        throw DataException("Sun sights: at least " + std::to_string(least) + " are needed.");
    }
}

/// Random part of the covariance and columns of the common errors.
struct Errors {
    Eigen::VectorXd              random;    // variances
    std::vector<Eigen::VectorXd> common;    // effect of one standard deviation

    [[nodiscard]] Eigen::MatrixXd covariance() const
    {
        Eigen::MatrixXd q = random.asDiagonal();
        for (const Eigen::VectorXd& g : common) q += g * g.transpose();
        return q;
    }
};

double square(double x) { return x * x; }

/// Radii of curvature of the ellipsoid with the height [m]: meridian, prime vertical.
Eigen::Vector2d radii(const SkySite& site)
{
    const loki::math::Ellipsoid e  = loki::math::makeEllipsoid(loki::math::EllipsoidModel::GRS80);
    const double                e2 = e.f * (2.0 - e.f);
    const double                w  = 1.0 - e2 * square(std::sin(site.latitude));
    return {e.a * (1.0 - e2) / (w * std::sqrt(w)) + site.height, e.a / std::sqrt(w) + site.height};
}

} // namespace

// ---- azimuth of a target ---------------------------------------------------------------

TargetAzimuth targetAzimuth(const std::vector<SunSight>& sights, const SkySite& site,
                            const SightAccuracy& accuracy, double significance)
{
    requireSights(sights, 1);
    const SunEphemeris ephemeris = ephemerisOf(sights);
    const bool         faces     = bothFaces(sights);
    const auto         n         = static_cast<Eigen::Index>(sights.size());
    const Eigen::Vector2d radius = radii(site);

    TargetAzimuth   out;
    Eigen::MatrixXd A = Eigen::MatrixXd::Ones(n, faces ? 2 : 1);
    Eigen::VectorXd l(n), randomPart(n), clock(n), axes(n), tiltNorth(n), tiltEast(n), north(n), east(n);
    double          start = 0.0;
    for (std::size_t i = 0; i < sights.size(); ++i) {
        const SunSight& s = sights[i];
        const auto      k = static_cast<Eigen::Index>(i);
        SightResidual   r;
        r.sun = ephemeris.inSky(s.time, site);
        if (r.sun.elevation < LOWEST_SIGHT) {
            throw DataException("Sun sight " + std::to_string(i + 1) + ", " + s.time.text(TimeScale::UTC, 0)
                                + " UTC: the Sun was under the horizon. Check the time zone and the place.");
        }
        const double cosH = std::cos(r.sun.elevation), tanH = std::tan(r.sun.elevation);
        const double half = std::sin(r.sun.semidiameter) / cosH;
        if (!(half < 1.0)) throw DataException("Sun sight " + std::to_string(i + 1) + ": the Sun is in the zenith.");
        const double azimuth = r.sun.azimuth + s.edge * std::asin(half);
        r.observed = azimuth + s.target - s.sun;
        if (i == 0) start = r.observed;
        l[k] = std::remainder(r.observed - start, TWO_PI);
        r.observed = start + l[k];
        out.adjustment.sights.push_back(r);

        const auto turned = [&](double dt, double dNorth, double dEast) {
            const SkySite at{site.latitude + dNorth / radius[0],
                             site.longitude + dEast / (radius[1] * std::cos(site.latitude)), site.height};
            return std::remainder(ephemeris.inSky(s.time.plusSeconds(dt), at).azimuth - r.sun.azimuth, TWO_PI);
        };
        const double rate = (turned(DERIVATIVE_TIME, 0, 0) - turned(-DERIVATIVE_TIME, 0, 0)) / (2.0 * DERIVATIVE_TIME);
        constexpr double STEP = 100.0;      // m
        // An error of the pointing grows with the elevation in the horizontal circle.
        randomPart[k] = square(accuracy.reading) * (1.0 + 1.0 / square(cosH)) + square(rate * accuracy.time);
        clock[k]      = rate * accuracy.clock;
        axes[k]       = sign(s) * tanH;
        tiltNorth[k]  = accuracy.level * tanH * std::sin(r.sun.azimuth);
        tiltEast[k]   = accuracy.level * tanH * std::cos(r.sun.azimuth);
        north[k]      = accuracy.site / (2.0 * STEP) * (turned(0, STEP, 0) - turned(0, -STEP, 0));
        east[k]       = accuracy.site / (2.0 * STEP) * (turned(0, 0, STEP) - turned(0, 0, -STEP));
    }
    Errors errors{randomPart, {clock, tiltNorth, tiltEast, north, east}};
    if (faces) A.col(1) = axes;
    else errors.common.push_back(accuracy.instrument * axes);

    const Eigen::MatrixXd sigma = errors.covariance();
    Adjustment            adjustment(sights.size(), significance);
    const Solution s = adjustment.run([&](const std::vector<Eigen::Index>& rows) { return solve(A, l, sigma, rows); },
                                      A.cols());
    if (s.singular) throw DataException("Sun sights: the azimuth cannot be computed from these sights.");
    adjustment.report(s, sigma, A.cols(), out.adjustment);

    const std::vector<Eigen::Index> rows     = usedRows(adjustment.used());
    const Eigen::RowVectorXd        g        = s.gain.row(0);
    const Eigen::VectorXd           variance = randomPart(rows);
    out.azimuth     = start + s.x[0] - TWO_PI * std::floor((start + s.x[0]) / TWO_PI);
    out.sigma       = std::sqrt(out.adjustment.varianceFactor * s.covariance(0, 0));
    out.randomSigma = std::sqrt(out.adjustment.varianceFactor * g.cwiseAbs2() * variance);
    for (SightResidual& r : out.adjustment.sights) {
        r.observed = r.observed - TWO_PI * std::floor(r.observed / TWO_PI);
    }
    if (faces) {
        // For the average elevation, the axes act with its tangent.
        out.adjustment.instrument      = s.x[1];
        out.adjustment.instrumentSigma = std::sqrt(out.adjustment.varianceFactor * s.covariance(1, 1));
    }
    return out;
}

// ---- latitude and longitude ------------------------------------------------------------

namespace {

/// Measured elevations and the computed ones at any place.
class Elevations {
public:
    Elevations(const std::vector<SunSight>& sights, const Atmosphere& air, const SkySite& guess,
               const SightAccuracy& accuracy)
        : m_sights(sights), m_ephemeris(ephemerisOf(sights)), m_height(guess.height), m_accuracy(accuracy),
          m_faces(bothFaces(sights)), m_observed(static_cast<Eigen::Index>(sights.size()))
    {
        for (std::size_t i = 0; i < sights.size(); ++i) {
            const SunSight& s = sights[i];
            m_refraction.push_back(loki::geodesy::refraction(s.sun, air, guess.latitude, guess.height));
            // The semidiameter does not depend on the place within 0.005 arcsec.
            m_observed[static_cast<Eigen::Index>(i)] = s.sun - m_refraction.back()
                                                     - s.edge * m_ephemeris.inSky(s.time, guess).semidiameter;
        }
    }

    [[nodiscard]] Eigen::Index unknowns() const { return m_faces ? 3 : 2; }
    [[nodiscard]] bool         faces() const { return m_faces; }
    [[nodiscard]] double       observed(std::size_t i) const { return m_observed[static_cast<Eigen::Index>(i)]; }
    [[nodiscard]] double       refractionOf(std::size_t i) const { return m_refraction[i]; }
    [[nodiscard]] SunInSky     sun(std::size_t i, const SkySite& at) const
    {
        return m_ephemeris.inSky(m_sights[i].time, at);
    }

    /// Sum of squares of the differences at a place, for the search; few sights are enough.
    [[nodiscard]] double misfit(const SkySite& at) const
    {
        constexpr std::size_t MAX = 24;
        const std::size_t     count = std::min(MAX, m_sights.size());
        double                sum   = 0.0;
        for (std::size_t k = 0; k < count; ++k) {
            const std::size_t i = count == 1 ? 0 : k * (m_sights.size() - 1) / (count - 1);
            sum += square(observed(i) - sun(i, at).elevation);
        }
        return sum;
    }

    /// Model linear in a small movement [rad] to the north and east, and the covariance of the sights.
    void linear(const SkySite& at, Eigen::MatrixXd& A, Eigen::VectorXd& l, Errors& errors) const
    {
        const Eigen::Index n = m_observed.size();
        A.resize(n, unknowns());
        l.resize(n);
        errors.random.resize(n);
        Eigen::VectorXd clock(n), index(n), tiltNorth(n), tiltEast(n), air(n);
        for (Eigen::Index k = 0; k < n; ++k) {
            const auto      i = static_cast<std::size_t>(k);
            const SunSight& s = m_sights[i];
            const SunInSky  c = sun(i, at);
            const double rate = (m_ephemeris.inSky(s.time.plusSeconds(DERIVATIVE_TIME), at).elevation
                                 - m_ephemeris.inSky(s.time.plusSeconds(-DERIVATIVE_TIME), at).elevation)
                                / (2.0 * DERIVATIVE_TIME);
            A(k, 0) = std::cos(c.azimuth);
            A(k, 1) = std::sin(c.azimuth);
            if (m_faces) A(k, 2) = sign(s);
            l[k]             = m_observed[k] - c.elevation;
            errors.random[k] = square(m_accuracy.reading) + square(rate * m_accuracy.time);
            clock[k]         = rate * m_accuracy.clock;
            index[k]         = sign(s) * m_accuracy.instrument;
            tiltNorth[k]     = m_accuracy.level * A(k, 0);
            tiltEast[k]      = m_accuracy.level * A(k, 1);
            air[k]           = m_accuracy.refractionShare * m_refraction[i];
        }
        errors.common = {clock, tiltNorth, tiltEast, air};
        if (!m_faces) errors.common.push_back(index);
    }

    /// Moves the place until the sights fit; false if it does not converge.
    bool iterate(SkySite& at, const std::vector<Eigen::Index>& rows, Solution& s, Eigen::MatrixXd& sigma) const
    {
        constexpr int    MAX_STEPS = 50;
        constexpr double MAX_STEP = 0.2, DONE = 1.0e-11, POLE = 1.0e-7;    // rad
        for (int step = 0; step < MAX_STEPS; ++step) {
            Eigen::MatrixXd A;
            Eigen::VectorXd l;
            Errors          errors;
            linear(at, A, l, errors);
            sigma = errors.covariance();
            s     = solve(A, l, sigma, rows);
            if (s.singular) return false;
            Eigen::Vector2d move = s.x.head<2>();
            const double    size = move.norm();
            if (size < DONE) return true;
            if (size > MAX_STEP) move *= MAX_STEP / size;
            // A step over a pole must not end outside of the range of latitudes.
            const double lat = std::clamp(at.latitude + move[0], -PI / 2 + POLE, PI / 2 - POLE);
            at.longitude = std::remainder(at.longitude + move[1] / std::cos(at.latitude), TWO_PI);
            at.latitude  = lat;
        }
        return false;
    }

    /// Places of the local minima of the misfit on the whole Earth.
    [[nodiscard]] std::vector<SkySite> search() const
    {
        constexpr int    ROWS = 37, COLUMNS = 72;
        constexpr double STEP = PI / 36.0, EDGE = 1.0e-3;
        const auto site = [&](int r, int c) {
            return SkySite{std::clamp(-PI / 2 + r * STEP, -PI / 2 + EDGE, PI / 2 - EDGE), -PI + c * STEP, m_height};
        };
        Eigen::MatrixXd value(ROWS, COLUMNS);
        for (int r = 0; r < ROWS; ++r) {
            for (int c = 0; c < COLUMNS; ++c) value(r, c) = misfit(site(r, c));
        }
        std::vector<std::pair<double, SkySite>> minima;
        for (int r = 0; r < ROWS; ++r) {
            for (int c = 0; c < COLUMNS; ++c) {
                bool least = true;
                for (int dr = -1; dr <= 1 && least; ++dr) {
                    for (int dc = -1; dc <= 1 && least; ++dc) {
                        if (r + dr < 0 || r + dr >= ROWS) continue;
                        least = value(r, c) <= value(r + dr, (c + dc + COLUMNS) % COLUMNS);
                    }
                }
                if (least) minima.emplace_back(value(r, c), site(r, c));
            }
        }
        std::sort(minima.begin(), minima.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
        constexpr std::size_t KEPT = 12;
        std::vector<SkySite>  out;
        for (std::size_t i = 0; i < std::min(KEPT, minima.size()); ++i) out.push_back(minima[i].second);
        return out;
    }

private:
    const std::vector<SunSight>& m_sights;
    SunEphemeris                 m_ephemeris;
    double                       m_height;
    SightAccuracy                m_accuracy;
    bool                         m_faces;
    Eigen::VectorXd              m_observed;
    std::vector<double>          m_refraction;
};

double apart(const SkySite& a, const SkySite& b)
{
    return geodesicInverse(a.latitude * TO_DEG, a.longitude * TO_DEG, b.latitude * TO_DEG, b.longitude * TO_DEG,
                           meanSphere()).distance;
}

/// Places that fit the sights, the best one first, with v'Pv.
std::vector<std::pair<double, SkySite>> candidates(const Elevations& model, const std::vector<Eigen::Index>& rows,
                                                   const SkySite& guess)
{
    constexpr double     SAME = 1000.0;     // m
    std::vector<SkySite> starts = model.search();
    starts.push_back(guess);
    std::vector<std::pair<double, SkySite>> out;
    for (SkySite at : starts) {
        Solution        s;
        Eigen::MatrixXd sigma;
        if (!model.iterate(at, rows, s, sigma)) continue;
        // Elevations can fit also on the night side, below the horizon.
        if (std::any_of(rows.begin(), rows.end(), [&](Eigen::Index k) {
                return model.sun(static_cast<std::size_t>(k), at).elevation < 2.0 * LOWEST_SIGHT; })) continue;
        if (std::any_of(out.begin(), out.end(), [&](const auto& c) { return apart(c.second, at) < SAME; })) continue;
        out.emplace_back(s.vTPv, at);
    }
    std::sort(out.begin(), out.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    return out;
}

} // namespace

SunFix sunFix(const std::vector<SunSight>& sights, const Atmosphere& air, const SkySite& guess,
              const SightAccuracy& accuracy, double significance)
{
    requireSights(sights, bothFaces(sights) ? 3 : 2);
    const Elevations model(sights, air, guess, accuracy);
    const std::vector<std::pair<double, SkySite>> places =
        candidates(model, usedRows(std::vector<bool>(sights.size(), true)), guess);
    if (places.empty()) {
        throw ConvergenceException("Sun sights: no place on the Earth fits the elevations. Check the times, and "
                                   "measure the Sun in different directions, at least a few hours apart.");
    }
    // The difference of v'Pv of two places is compared with the chi-square distribution (2 unknowns).
    constexpr double LIMIT = 13.8;          // probability 0.999
    SunFix           out;
    std::size_t      best = 0;
    for (std::size_t i = 1; i < places.size(); ++i) {
        if (places[i].first - places[0].first > LIMIT) break;
        if (apart(places[i].second, guess) < apart(places[best].second, guess)) best = i;
    }
    for (std::size_t i = 0; i < places.size() && !out.other; ++i) {
        if (i != best && places[i].first - places[0].first <= LIMIT) out.other = places[i].second;
    }
    out.site = places[best].second;

    Eigen::MatrixXd sigma;
    Adjustment      adjustment(sights.size(), significance);
    const Solution  s = adjustment.run([&](const std::vector<Eigen::Index>& rows) {
        Solution x;
        if (!model.iterate(out.site, rows, x, sigma) && !x.singular) {
            throw ConvergenceException("Sun sights: the computation of the position does not converge.");
        }
        return x;
    }, model.unknowns());
    if (s.singular) throw DataException("Sun sights: the Sun was nearly in one direction, the position is not determined.");

    for (std::size_t i = 0; i < sights.size(); ++i) {
        SightResidual r;
        r.sun        = model.sun(i, out.site);
        r.observed   = model.observed(i);
        r.refraction = model.refractionOf(i);
        out.adjustment.sights.push_back(r);
    }
    adjustment.report(s, sigma, model.unknowns(), out.adjustment);

    Eigen::MatrixXd A;
    Eigen::VectorXd l;
    Errors          errors;
    model.linear(out.site, A, l, errors);
    const std::vector<Eigen::Index> rows  = usedRows(adjustment.used());
    const Eigen::MatrixXd           gain  = s.gain.topRows(2);
    const Eigen::VectorXd           var   = errors.random(rows);
    const Eigen::Matrix2d           scale = radii(out.site).asDiagonal();
    const double                    f     = out.adjustment.varianceFactor;
    out.covariance       = f * scale * s.covariance.topLeftCorner<2, 2>() * scale;
    out.randomCovariance = f * scale * gain * var.asDiagonal() * gain.transpose() * scale;
    if (model.faces()) {
        out.adjustment.instrument      = s.x[2];
        out.adjustment.instrumentSigma = std::sqrt(f * s.covariance(2, 2));
    }
    return out;
}

} // namespace loki::geodesy
