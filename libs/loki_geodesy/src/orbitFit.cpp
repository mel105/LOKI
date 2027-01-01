#include <loki/geodesy/orbitFit.hpp>

#include "networkTests.hpp"

#include <loki/core/exceptions.hpp>
#include <loki/stats/distributions.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <optional>
#include <string>

using namespace loki;

namespace loki::geodesy {

namespace {

constexpr int STATE = 6;
constexpr int AXES  = 3;

using Observations = std::vector<ObservedPosition>;

/// Axes up, along the flight, across it as rows.
Eigen::Matrix3d orbitAxes(const OrbitState& s)
{
    Eigen::Matrix3d m;
    m.row(0) = s.position.normalized();
    m.row(2) = s.position.cross(s.velocity).normalized();
    m.row(1) = m.row(2).cross(m.row(0));
    return m;
}

double circularPeriod(double radius)
{
    return 2.0 * std::numbers::pi * std::sqrt(radius * radius * radius / EARTH_GM);
}

/// State at the first observation from pairs of near positions; the ellipse that fits the others best wins.
OrbitState firstState(const Observations& obs)
{
    constexpr double      MIN_ANGLE = 0.05, MAX_ANGLE = 2.6;    // rad between both positions
    constexpr double      LONGEST = 0.33, SCORED = 0.5;         // of a revolution
    constexpr std::size_t MAX_PAIRS = 60;
    std::optional<OrbitState> best;
    double                    bestScore = std::numeric_limits<double>::infinity();
    std::size_t               pairs     = 0;
    const auto attempt = [&](std::size_t i, std::size_t k) {
        ++pairs;
        try {
            const OrbitState     s{obs[i].position,
                               velocityBetween(obs[i].position, obs[k].position, obs[k].time.secondsSince(obs[i].time))};
            const KeplerianOrbit ellipse(obs[i].time, s);
            const double         reach = SCORED * circularPeriod(s.position.norm());
            std::vector<double>  miss;
            for (const ObservedPosition& o : obs) {
                if (std::abs(o.time.secondsSince(obs[i].time)) > reach) continue;
                miss.push_back((ellipse.at(o.time).position - o.position).norm());
            }
            const auto middle = miss.begin() + static_cast<std::ptrdiff_t>(miss.size() / 2);
            std::nth_element(miss.begin(), middle, miss.end());
            if (*middle >= bestScore) return;
            best      = ellipse.at(obs.front().time);
            bestScore = *middle;
        } catch (const LOKIException&) {
            // No ellipse goes through this pair, another one decides.
        }
    };
    // The widest pairs are the most accurate ones; near pairs are used only if there is nothing else.
    for (const double smallest : {MIN_ANGLE, 1.0e-4}) {
        for (std::size_t i = 0; i < obs.size() && pairs < MAX_PAIRS; ++i) {
            for (std::size_t k = i + 1; k < obs.size() && pairs < MAX_PAIRS; ++k) {
                const Eigen::Vector3d &a = obs[i].position, &b = obs[k].position;
                const double dt = obs[k].time.secondsSince(obs[i].time);
                if (dt > LONGEST * circularPeriod(std::min(a.norm(), b.norm()))) break;
                const double angle = std::atan2(a.cross(b).norm(), a.dot(b));
                if (dt > 0.0 && angle > smallest && angle < MAX_ANGLE) attempt(i, k);
            }
        }
        if (best) return *best;
    }
    throw DataException("No orbit goes through the positions. At least two of them must be closer in time than a third "
                        "of a revolution, in the right units, time scale and system.");
}

/// Least squares for a model of forces.
class Fit {
public:
    Fit(const Observations& obs, const OrbitFitOptions& options, const std::shared_ptr<const EarthOrientation>& earth)
        : m_obs(obs), m_options(options), m_forces(options.forces), m_earth(earth), m_used(obs.size(), true)
    {
        for (const ObservedPosition& o : obs) {
            const Eigen::LLT<Eigen::Matrix3d> llt(o.covariance);
            if (llt.info() != Eigen::Success) throw DataException("The accuracy of every position must be positive.");
            m_whiten.push_back(llt.matrixL().solve(Eigen::Matrix3d::Identity()));
        }
    }

    OrbitFit run()
    {
        constexpr double FIRST_PART = 0.6, GROWTH = 4.0;        // of a revolution; of the interval
        const int         unknowns  = STATE + (m_options.estimateSunlight ? 1 : 0);
        const std::size_t n         = m_obs.size();
        if (AXES * static_cast<int>(n) < unknowns) {
            throw DataException("Only " + std::to_string(n) + " positions, at least three are needed.");
        }
        m_state       = firstState(m_obs);
        double length = FIRST_PART * circularPeriod(m_state.position.norm());
        for (std::size_t count = 0; count < n; length *= GROWTH) {
            std::size_t next = count;
            while (next < n && (next < 3 || _seconds(next) <= length)) ++next;
            if (next == count) continue;
            count = next;
            if (count < n) _iterate(count, false);
        }
        _iterate(n, m_options.estimateSunlight);
        while (m_options.removeOutliers && _removeWorst()) _iterate(n, m_options.estimateSunlight);
        return _result();
    }

private:
    const Observations&                     m_obs;
    OrbitFitOptions                         m_options;
    OrbitForces                             m_forces;
    std::shared_ptr<const EarthOrientation> m_earth;
    std::vector<bool>                       m_used;
    std::vector<Eigen::Matrix3d>            m_whiten;       ///< Gives the residuals the unit covariance.
    OrbitState                              m_state;
    // Of the last solution.
    std::vector<Eigen::Vector3d> m_residual;                ///< Measured minus computed [m].
    std::vector<OrbitState>      m_orbit;
    Eigen::MatrixXd              m_design;                  ///< Derivatives of the positions.
    Eigen::MatrixXd              m_cofactor;                ///< Inverse of the normal matrix.
    double                       m_vTPv{0.0};
    int                          m_dof{0};

    [[nodiscard]] double _seconds(std::size_t i) const { return m_obs[i].time.secondsSince(m_obs.front().time); }

    [[nodiscard]] std::vector<OrbitState> _positions(const OrbitState& s, const OrbitForces& f, std::size_t count) const
    {
        const NumericalOrbit    orbit(m_obs.front().time, s, f, m_earth, m_obs.front().time, m_obs[count - 1].time);
        std::vector<OrbitState> out;
        for (std::size_t i = 0; i < count; ++i) out.push_back(orbit.at(m_obs[i].time));
        return out;
    }

    /// Derivatives by differences of orbits with the largest forces only, this is enough for the iteration.
    [[nodiscard]] Eigen::MatrixXd _derivatives(std::size_t count, bool sunlight) const
    {
        constexpr double METRES = 10.0, SPEED = 0.01, AREA = 0.01;
        OrbitForces      f{std::min(m_forces.degree, 2), m_forces.flattening, false, false, false};
        Eigen::MatrixXd  d(AXES * static_cast<Eigen::Index>(count), sunlight ? STATE + 1 : STATE);
        const auto       base = _positions(m_state, f, count);
        for (Eigen::Index k = 0; k < d.cols(); ++k) {
            OrbitState s    = m_state;
            OrbitForces g   = f;
            const double by = k < AXES ? METRES : k < STATE ? SPEED : AREA;
            if (k < AXES) s.position[k] += by;
            else if (k < STATE) s.velocity[k - AXES] += by;
            else g.sunlight = by;
            const auto moved = _positions(s, g, count);
            for (std::size_t i = 0; i < count; ++i) {
                d.block<AXES, 1>(AXES * static_cast<Eigen::Index>(i), k) = (moved[i].position - base[i].position) / by;
            }
        }
        return d;
    }

    /// Method of Gauss and Newton on the first positions.
    void _iterate(std::size_t count, bool sunlight)
    {
        constexpr int    MAX_ITERATIONS = 25;
        constexpr double DONE = 1.0e-4, ROUGH = 1.0e-3;     // m; part of the residuals, for a part of the data
        constexpr double FAR = 100.0;                       // m, a smaller change keeps the derivatives
        double           last = 2.0 * FAR;
        for (int iteration = 0; iteration < MAX_ITERATIONS; ++iteration) {
            m_orbit = _positions(m_state, m_forces, count);
            m_residual.clear();
            for (std::size_t i = 0; i < count; ++i) m_residual.push_back(m_obs[i].position - m_orbit[i].position);
            if (last > FAR) m_design = _derivatives(count, sunlight);
            const Eigen::VectorXd dx = _solve(count);
            const double          change = (m_design * dx).cwiseAbs().maxCoeff();
            last                     = change;
            m_state.position += dx.head<AXES>();
            m_state.velocity += dx.segment<AXES>(AXES);
            if (sunlight) m_forces.sunlight += dx(STATE);
            double size = 0.0;
            for (const Eigen::Vector3d& v : m_residual) size = std::max(size, v.norm());
            if (change < DONE || (count < m_obs.size() && change < ROUGH * size)) {
                if (count < m_obs.size()) return;
                // The residuals belong to the last state, the change is smaller than any accuracy.
                for (std::size_t i = 0; i < count; ++i) {
                    m_residual[i] -= m_design.block(AXES * static_cast<Eigen::Index>(i), 0, AXES, dx.size()) * dx;
                }
                return;
            }
        }
        throw ConvergenceException("The orbit does not fit the positions. Check their units, time scale and system.");
    }

    Eigen::VectorXd _solve(std::size_t count)
    {
        const Eigen::Index unknowns = m_design.cols();
        Eigen::MatrixXd    a        = Eigen::MatrixXd::Zero(m_design.rows(), unknowns);
        Eigen::VectorXd    l        = Eigen::VectorXd::Zero(m_design.rows());
        m_dof                       = -static_cast<int>(unknowns);
        for (std::size_t i = 0; i < count; ++i) {
            if (!m_used[i]) continue;
            const Eigen::Index row = AXES * static_cast<Eigen::Index>(i);
            a.middleRows<AXES>(row) = m_whiten[i] * m_design.middleRows<AXES>(row);
            l.segment<AXES>(row)    = m_whiten[i] * m_residual[i];
            m_dof += AXES;
        }
        // Metres, metres a second and the sunlight have very different sizes.
        const Eigen::VectorXd scale = a.colwise().norm().cwiseInverse();
        const Eigen::ColPivHouseholderQR<Eigen::MatrixXd> qr(a * scale.asDiagonal());
        if (!scale.allFinite() || qr.rank() < unknowns) {
            throw SingularMatrixException("The positions do not determine the orbit, they are too near each other.");
        }
        const Eigen::VectorXd dx = scale.asDiagonal() * qr.solve(l);
        const Eigen::MatrixXd r  = qr.matrixR().topLeftCorner(unknowns, unknowns).triangularView<Eigen::Upper>();
        const Eigen::MatrixXd inverse = r.triangularView<Eigen::Upper>().solve(Eigen::MatrixXd::Identity(unknowns, unknowns));
        const Eigen::MatrixXd root    = scale.asDiagonal() * (qr.colsPermutation() * inverse);
        m_cofactor                    = root * root.transpose();
        m_vTPv                        = (l - a * dx).squaredNorm();
        return dx;
    }

    /// Chance of such a residual of a good position, NaN if it cannot be tested.
    [[nodiscard]] double _pValue(std::size_t i) const
    {
        constexpr double      NONE = std::numeric_limits<double>::quiet_NaN();
        const Eigen::MatrixXd a = m_whiten[i] * m_design.middleRows<AXES>(AXES * static_cast<Eigen::Index>(i));
        const Eigen::Matrix3d q = Eigen::Matrix3d::Identity() - a * m_cofactor * a.transpose();
        const Eigen::Vector3d v = m_whiten[i] * m_residual[i];
        const Eigen::LDLT<Eigen::Matrix3d> ldlt(q);
        if (m_dof < 1 || ldlt.vectorD().minCoeff() < MIN_REDUNDANCY) return NONE;
        return correctionPValue(v.dot(ldlt.solve(v)), AXES, m_vTPv, m_dof, m_options.aPosteriori);
    }

    /// A limit for one position that holds for all of them together.
    [[nodiscard]] double _limit() const
    {
        return m_options.significance / static_cast<double>(std::count(m_used.begin(), m_used.end(), true));
    }

    /// Leaves out the position with the smallest p-value under the limit.
    bool _removeWorst()
    {
        constexpr double MAX_PART = 0.25;
        std::size_t      worst = m_obs.size();
        double           least = _limit(), largest = 0.0;
        for (std::size_t i = 0; i < m_obs.size(); ++i) {
            if (!m_used[i]) continue;
            const double p = _pValue(i);
            if (!(p < least) && !(p == least && worst < m_obs.size())) continue;
            // Very large errors have all p = 0, then the size decides.
            const double size = (m_whiten[i] * m_residual[i]).norm();
            if (p == least && size <= largest) continue;
            worst   = i;
            least   = p;
            largest = size;
        }
        if (worst == m_obs.size()) return false;
        m_used[worst]   = false;
        const auto left = static_cast<double>(std::count(m_used.begin(), m_used.end(), false));
        if (left > MAX_PART * static_cast<double>(m_obs.size())) {
            throw DataException("More than a quarter of the positions does not fit the orbit. Check the accuracy in the "
                                "file and the forces, or use fit.outliers = \"report\".");
        }
        return true;
    }

    [[nodiscard]] OrbitFit _result() const
    {
        OrbitFit r;
        r.epoch  = m_obs.front().time;
        r.state  = m_state;
        r.forces = m_forces;
        r.dof    = m_dof;
        r.sigma0 = m_dof > 0 ? std::sqrt(m_vTPv / m_dof) : std::numeric_limits<double>::quiet_NaN();
        if (m_dof > 0) {
            const double lower = stats::chi2Cdf(m_vTPv, m_dof);
            r.globalPValue     = 2.0 * std::min(lower, 1.0 - lower);
        } else {
            r.globalPValue = std::numeric_limits<double>::quiet_NaN();
        }
        r.covariance = m_cofactor * (m_options.aPosteriori ? r.sigma0 * r.sigma0 : 1.0);
        double sum = 0.0;
        int    count = 0;
        for (std::size_t i = 0; i < m_obs.size(); ++i) {
            OrbitResidual x;
            x.time       = m_obs[i].time;
            x.orbit      = m_orbit[i];
            x.difference = orbitAxes(m_orbit[i]) * m_residual[i];
            x.used       = m_used[i];
            const auto a = m_design.middleRows<AXES>(AXES * static_cast<Eigen::Index>(i));
            x.sigma      = std::sqrt((a * r.covariance * a.transpose()).trace());
            if (x.used) {
                x.pValue     = _pValue(i);
                x.suspicious = x.pValue < _limit();
                sum += m_residual[i].squaredNorm();
                ++count;
            }
            r.residuals.push_back(x);
        }
        r.rms = std::sqrt(sum / count);
        return r;
    }
};

} // namespace

// Universal variable z = square of the change of the eccentric anomaly (Curtis, Orbital Mechanics, 5.3).
Eigen::Vector3d velocityBetween(const Eigen::Vector3d& first, const Eigen::Vector3d& second, double seconds)
{
    constexpr double HYPERBOLA = -40.0, TURN = 4.0 * std::numbers::pi * std::numbers::pi;
    constexpr int    HALVINGS = 200;
    const double     r1 = first.norm(), r2 = second.norm();
    const double     cosine = first.dot(second) / (r1 * r2);
    const double     a = first.cross(second).norm() / (r1 * r2) * std::sqrt(r1 * r2 / (1.0 - cosine));
    if (!(a > 0.0) || !(seconds > 0.0)) throw AlgorithmException("velocityBetween: no orbit through the positions.");
    const auto stumpffC = [](double z) {
        if (std::abs(z) < 1.0e-3) return 0.5 - z / 24.0 + z * z / 720.0;
        return z > 0.0 ? (1.0 - std::cos(std::sqrt(z))) / z : (std::cosh(std::sqrt(-z)) - 1.0) / -z;
    };
    const auto stumpffS = [](double z) {
        if (std::abs(z) < 1.0e-3) return 1.0 / 6.0 - z / 120.0 + z * z / 5040.0;
        const double q = std::sqrt(std::abs(z));
        return z > 0.0 ? (q - std::sin(q)) / (q * q * q) : (std::sinh(q) - q) / (q * q * q);
    };
    const auto yOf  = [&](double z) { return r1 + r2 + a * (z * stumpffS(z) - 1.0) / std::sqrt(stumpffC(z)); };
    const auto time = [&](double z) {
        const double y = yOf(z);
        if (y < 0.0) return -1.0;       // the time grows with z, here it is not long enough
        return (std::pow(y / stumpffC(z), 1.5) * stumpffS(z) + a * std::sqrt(y)) / std::sqrt(EARTH_GM);
    };
    double low = HYPERBOLA, high = TURN;
    for (int i = 0; i < HALVINGS; ++i) {
        const double middle = 0.5 * (low + high);
        (time(middle) < seconds ? low : high) = middle;
    }
    const double y = yOf(high);
    if (!(y > 0.0) || std::abs(time(high) - seconds) > 1.0e-6 * seconds) {
        throw AlgorithmException("velocityBetween: no orbit through the positions.");
    }
    const double f = 1.0 - y / r1, g = a * std::sqrt(y / EARTH_GM);
    return (second - f * first) / g;
}

OrbitFit fitOrbit(const std::vector<ObservedPosition>& observed, const OrbitFitOptions& options,
                  const std::shared_ptr<const EarthOrientation>& earth)
{
    if (observed.size() < 3) {
        throw DataException("Only " + std::to_string(observed.size()) + " positions, at least three are needed.");
    }
    return Fit(observed, options, earth).run();
}

OrbitElements elementsAccuracy(const OrbitState& state, const Eigen::MatrixXd& covariance)
{
    using Vector6 = Eigen::Matrix<double, STATE, 1>;
    constexpr double TURN  = 2.0 * std::numbers::pi;
    const auto       value = [](const OrbitElements& e) {
        Vector6 v;
        v << e.semiMajorAxis, e.eccentricity, e.inclination, e.node, e.perigee, e.meanAnomaly;
        return v;
    };
    Eigen::Matrix<double, STATE, STATE> j;
    for (int k = 0; k < STATE; ++k) {
        const double by = k < AXES ? 1.0 : 1.0e-3;      // m, m/s
        OrbitState   a = state, b = state;
        (k < AXES ? a.position[k] : a.velocity[k - AXES]) -= by;
        (k < AXES ? b.position[k] : b.velocity[k - AXES]) += by;
        Vector6 d = value(elementsFromState(b)) - value(elementsFromState(a));
        for (int i = 2; i < STATE; ++i) d(i) = std::remainder(d(i), TURN);
        j.col(k) = d / (2.0 * by);
    }
    const Vector6 s = (j * covariance.topLeftCorner<STATE, STATE>() * j.transpose()).diagonal().cwiseMax(0.0).cwiseSqrt();
    return {s(0), s(1), s(2), s(3), s(4), s(5)};
}

Eigen::Vector3d orbitDifference(const Eigen::Vector3d& position, const OrbitState& orbit)
{
    return orbitAxes(orbit) * (position - orbit.position);
}

} // namespace loki::geodesy
