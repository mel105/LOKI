#include <loki/geodesy/loadLove.hpp>

#include <loki/core/exceptions.hpp>

#include <Eigen/Dense>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <string>

using namespace loki;

namespace loki::geodesy {

namespace {

using Matrix6 = Eigen::Matrix<double, 6, 6>;
using Vector6 = Eigen::Matrix<double, 6, 1>;

constexpr double START_FOLDS  = 25.0;       // integration starts where r^n is e^-25 of the surface
constexpr double MIN_START    = 1.0e-4;     // of the Earth radius
constexpr double MAX_STEP     = 0.005;      // in ln r
constexpr double STEP_GROWTH  = 0.5;        // of the exponent r^n in one step
constexpr double SHEAR_UNIT   = 1.0e11;     // [Pa], only for scaling
constexpr int    ALL_TO       = 30;         // degrees computed one by one
constexpr double DEGREE_RATIO = 1.12;       // of the next ones
constexpr double LIMIT_SHARE  = 2.0e-3;     // of the limit, where the table ends
constexpr double MIN_LAST     = 1.0e4;      // degree
constexpr double MAX_LAST     = 2.0e6;      // degree, a top layer about 20 m thick

/// Matrix exponential by the Taylor series of a small matrix and squaring.
template <typename Matrix>
Matrix exponential(const Matrix& a)
{
    constexpr double SMALL = 0.25;
    constexpr int    TERMS = 12;
    const double     norm  = a.cwiseAbs().rowwise().sum().maxCoeff();
    const int        half  = norm > SMALL ? static_cast<int>(std::ceil(std::log2(norm / SMALL))) : 0;
    const Matrix     small = a / std::exp2(half);
    Matrix           sum   = Matrix::Identity();
    for (int k = TERMS; k > 0; --k) sum = Matrix::Identity() + small * sum / k;
    for (int k = 0; k < half; ++k) sum = (sum * sum).eval();
    return sum;
}

/**
 * Solves dy/d(ln r) = A(r) y from one radius to another, fourth order in the step (Magnus).
 * After every step tidy() may normalise the solution.
 */
template <typename Matrix, typename Solution, typename System, typename Tidy>
void integrate(Solution& y, double from, double to, int degree, const System& system, const Tidy& tidy)
{
    const double x0    = std::log(from);
    const double range = std::log(to) - x0;
    const double step  = std::min(MAX_STEP, STEP_GROWTH / std::max(1, degree));
    const int    count = std::max(1, static_cast<int>(std::ceil(range / step)));
    const double h     = range / count;
    const double shift = std::sqrt(3.0) / 6.0;
    for (int i = 0; i < count; ++i) {
        const Matrix a = system(std::exp(x0 + h * (i + 0.5 - shift)));
        const Matrix b = system(std::exp(x0 + h * (i + 0.5 + shift)));
        const Matrix m = 0.5 * h * (a + b) + std::sqrt(3.0) / 12.0 * h * h * (b * a - a * b);
        y = (exponential<Matrix>(m) * y).eval();
        tidy(y);
    }
}

/// 4 pi G from the gravity and the mass of the model.
double attraction(const EarthModel& e)
{
    return 4.0 * std::numbers::pi * e.surfaceGravity() * e.radius() * e.radius() / e.mass();
}

/// Units of y1..y6: metre, stress, metre, stress, potential, gravity.
Vector6 units(const EarthModel& e)
{
    const double g = e.surfaceGravity(), stress = SHEAR_UNIT / e.radius();
    return (Vector6() << 1.0, stress, 1.0, stress, g, g / e.radius()).finished();
}

/**
 * Equations of a solid layer for y1 radial movement, y2 radial stress, y3 tangential
 * movement, y4 tangential stress, y5 potential, y6 = dy5/dr - 4 pi G rho y1 + (n + 1) y5 / r.
 */
Matrix6 solidSystem(const EarthProperties& p, double r, int n, double fourPiG, const Vector6& unit)
{
    const double beta  = p.lambda + 2.0 * p.mu;
    const double gamma = p.mu * (3.0 * p.lambda + 2.0 * p.mu) / beta;
    const double nn    = static_cast<double>(n) * (n + 1);
    const double rg    = p.density * p.gravity;
    const double f     = fourPiG * p.density;
    Matrix6      m     = Matrix6::Zero();
    m.row(0) << -2.0 * p.lambda / beta, r / beta, p.lambda * nn / beta, 0.0, 0.0, 0.0;
    m.row(1) << 4.0 * gamma / r - 4.0 * rg, -4.0 * p.mu / beta, nn * (rg - 2.0 * gamma / r), nn,
                p.density * (n + 1), -p.density * r;
    m.row(2) << -1.0, 0.0, 1.0, r / p.mu, 0.0, 0.0;
    m.row(3) << rg - 2.0 * gamma / r, -p.lambda / beta,
                2.0 * p.mu / (beta * r) * (p.lambda * (2.0 * nn - 1.0) + 2.0 * p.mu * (nn - 1.0)),
                -3.0, -p.density, 0.0;
    m.row(4) << f * r, 0.0, 0.0, 0.0, -(n + 1.0), r;
    m.row(5) << f * (n + 1), 0.0, -f * nn, 0.0, 0.0, n - 1.0;
    return unit.cwiseInverse().asDiagonal() * m * unit.asDiagonal();
}

/// Compression of the whole Earth by a uniform load, only y1 and y2.
LoadLove degreeZero(const EarthModel& e, double fourPiG)
{
    const double    stress = SHEAR_UNIT / e.radius();
    const double    start  = MIN_START * e.radius();
    Eigen::Vector2d y;
    {
        const EarthProperties p = e.at(0, start);
        y << start, (3.0 * p.lambda + 2.0 * p.mu) / stress;
    }
    for (std::size_t i = 0; i < e.layers().size(); ++i) {
        const auto system = [&](double r) {
            const EarthProperties p     = e.at(i, r);
            const double          beta  = p.lambda + 2.0 * p.mu;
            const double          gamma = p.mu * (3.0 * p.lambda + 2.0 * p.mu) / beta;
            Eigen::Matrix2d       m;
            m << -2.0 * p.lambda / beta, r / beta * stress,
                 (4.0 * gamma / r - 4.0 * p.density * p.gravity) / stress, -4.0 * p.mu / beta;
            return m;
        };
        integrate<Eigen::Matrix2d>(y, std::max(start, e.bottom(i)), e.layers()[i].top, 0, system,
                                   [](Eigen::Vector2d&) {});
    }
    // Load with the potential 1 on the surface.
    const double g    = e.surfaceGravity();
    const double load = 1.0 / (fourPiG * e.radius());
    return {0, -g * load / (y(1) * stress) * y(0) * g, 0.0};
}

} // namespace

LoadLove loadLoveNumber(const EarthModel& e, int n)
{
    if (n < 0) throw DataException("loadLoveNumber: the degree must not be negative.");
    const double fourPiG = attraction(e);
    if (n == 0) return degreeZero(e, fourPiG);

    const Vector6     unit  = units(e);
    const std::size_t core  = e.fluidLayers();
    const double      start = e.radius() * std::max(MIN_START, std::exp(-START_FOLDS / n));
    std::size_t       first = 0;
    while (e.layers()[first].top <= start) ++first;

    Eigen::Matrix<double, 6, 3> y = Eigen::Matrix<double, 6, 3>::Zero();
    if (first < core) {
        // Fluid core: potential p and r * (dp/dr - (4 pi G rho / g - (n + 1) / r) p). The solid
        // inner core is taken as a fluid, which changes h of degree 2 by less than 0.0001.
        Eigen::Vector2d v(1.0, 2.0 * (n - 1));
        for (std::size_t i = first; i < core; ++i) {
            const auto system = [&](double r) {
                const EarthProperties p = e.at(i, r);
                const double          q = fourPiG * p.density / p.gravity * r;
                Eigen::Matrix2d       m;
                m << q - (n + 1), 1.0, 2.0 * (n - 1) * q, n - q;
                return m;
            };
            integrate<Eigen::Matrix2d>(v, std::max(start, e.bottom(i)), e.layers()[i].top, n, system,
                                       [](Eigen::Vector2d& s) { s /= s.cwiseAbs().maxCoeff(); });
        }
        const double          r = e.bottom(core);
        const EarthProperties p = e.at(core - 1, r);
        const double          f = fourPiG / p.gravity;
        // Three free values at the bottom of the mantle: potential, vertical and horizontal movement.
        const double p2 = -p.density * v(0);
        y.col(0) << 0.0, p2, 0.0, 0.0, v(0), v(1) / r - f * p2;
        const double s2 = p.density * p.gravity;
        y.col(1) << 1.0, s2, 0.0, 0.0, 0.0, -f * s2;
        y.col(2) << 0.0, 0.0, 1.0, 0.0, 0.0, 0.0;
        y = (unit.cwiseInverse().asDiagonal() * y).eval();
        first = core;
    } else {
        // Any start will do so deep, the parts that grow downwards vanish on the way up.
        y(0, 0) = y(2, 1) = y(4, 2) = 1.0;
    }
    for (std::size_t i = first; i < e.layers().size(); ++i) {
        const auto system = [&](double r) { return solidSystem(e.at(i, r), r, n, fourPiG, unit); };
        integrate<Matrix6>(y, std::max(start, e.bottom(i)), e.layers()[i].top, n, system, [](Eigen::Matrix<double, 6, 3>& s) {
            // The three solutions would become parallel.
            const Eigen::HouseholderQR<Eigen::Matrix<double, 6, 3>> qr(s);
            s = (qr.householderQ() * Eigen::Matrix<double, 6, 3>::Identity()).eval();
        });
    }
    y = (unit.asDiagonal() * y).eval();

    // Load with the potential 1 on the surface.
    const double    g    = e.surfaceGravity();
    const double    load = (2.0 * n + 1.0) / (fourPiG * e.radius());
    Eigen::Matrix3d boundary;
    Eigen::Vector3d right;
    if (n == 1) {
        // The load pulls the centre of the solid Earth, which is the origin: k = 0.
        boundary << y.row(1), y.row(3), y.row(4);
        right << -g * load, 0.0, 1.0;
    } else {
        boundary << y.row(1), y.row(3), y.row(5);
        right << -g * load, 0.0, fourPiG * load;
    }
    const Eigen::Vector3d scale = boundary.cwiseAbs().rowwise().maxCoeff().cwiseInverse();
    const Eigen::Vector3d c = (scale.asDiagonal() * boundary).eval().fullPivLu().solve(
        (scale.asDiagonal() * right).eval());
    const LoadLove out{n, y.row(0).dot(c) * g, n * y.row(2).dot(c) * g};
    if (!std::isfinite(out.h) || !std::isfinite(out.nl)) {
        throw AlgorithmException("loadLoveNumber: degree " + std::to_string(n) + " cannot be computed.");
    }
    return out;
}

LoveTable loadLoveTable(const EarthModel& e)
{
    LoveTable             t;
    const EarthProperties top = e.at(e.layers().size() - 1, e.radius());
    const double          f   = top.gravity * top.gravity / attraction(e);
    t.hLimit  = -f * (top.lambda + 2.0 * top.mu) / (top.mu * (top.lambda + top.mu));
    t.nlLimit = f / (top.lambda + top.mu);
    t.radius  = e.radius();
    t.mass    = e.mass();
    const auto near = [&](const LoadLove& l) {
        return std::abs(l.h - t.hLimit) < LIMIT_SHARE * std::abs(t.hLimit)
            && std::abs(l.nl - t.nlLimit) < LIMIT_SHARE * std::abs(t.nlLimit);
    };
    double n = 0.0;
    while (n < MIN_LAST || !near(t.rows.back())) {
        if (n > MAX_LAST) {
            throw AlgorithmException("loadLoveTable: the top layer of the Earth model is too thin, "
                                     "join it with the next one.");
        }
        t.rows.push_back(loadLoveNumber(e, static_cast<int>(n)));
        n = n < ALL_TO ? n + 1.0 : std::ceil(n * DEGREE_RATIO);
    }
    return t;
}

} // namespace loki::geodesy
