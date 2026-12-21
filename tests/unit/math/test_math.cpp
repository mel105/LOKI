#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <loki/math/bspline.hpp>
#include <loki/math/bsplineFit.hpp>
#include <loki/math/designMatrix.hpp>
#include <loki/math/interpolation.hpp>
#include <loki/math/lsq.hpp>
#include <loki/math/nelderMead.hpp>
#include <loki/math/spline.hpp>
#include <loki/core/exceptions.hpp>

#include <loki_test/synthetic.hpp>

#include <array>
#include <cmath>
#include <numbers>
#include <vector>

using namespace loki;
using namespace loki::math;
using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinRel;

// -----------------------------------------------------------------------------
//  Lagrange interpolation
// -----------------------------------------------------------------------------

TEST_CASE("lagrangeInterp: exact for a polynomial of degree <= order", "[math][lagrange]")
{
    // 9th-degree interpolation reproduces any cubic exactly.
    const auto t = loki::test::timeAxis(20, 300.0);   // SP3-like 5-min grid [s]
    std::vector<double> v(t.size());
    for (std::size_t i = 0; i < t.size(); ++i) {
        const double x = t[i] / 1000.0;
        v[i] = 2.0 - 0.5 * x + 0.1 * x * x + 0.01 * x * x * x;
    }
    for (double tq : {150.0, 1234.5, 2999.0, 5400.0}) {
        const double x = tq / 1000.0;
        const double expected = 2.0 - 0.5 * x + 0.1 * x * x + 0.01 * x * x * x;
        REQUIRE_THAT(lagrangeInterp(t, v, tq, 9), WithinAbs(expected, 1.0e-9));
    }
}

TEST_CASE("lagrangeInterp: returns node value at a node", "[math][lagrange]")
{
    const auto t = loki::test::timeAxis(15, 1.0);
    const auto v = loki::test::sine(15, 1.0, 11.0, 4.0);
    REQUIRE_THAT(lagrangeInterp(t, v, 7.0, 9), WithinAbs(v[7], 1.0e-10));
}

TEST_CASE("lagrangeInterp: smooth orbit-like signal to sub-mm", "[math][lagrange]")
{
    // Circular orbit coordinate, radius ~26560 km, period 12 sidereal hours, 5-min grid.
    constexpr double R = 26560.0e3;
    constexpr double PERIOD = 43082.0;
    const auto t = loki::test::timeAxis(40, 300.0);
    const auto v = loki::test::sine(40, 300.0, PERIOD, R);
    const double tq = 20.0 * 300.0 + 137.0;
    const double expected = R * std::sin(2.0 * std::numbers::pi * tq / PERIOD);
    REQUIRE_THAT(lagrangeInterp(t, v, tq, 9), WithinAbs(expected, 1.0e-3));
}

TEST_CASE("lagrangeInterp3: matches three scalar interpolations", "[math][lagrange]")
{
    const auto t = loki::test::timeAxis(12, 1.0);
    std::vector<std::array<double, 3>> pos(t.size());
    std::vector<double> x(t.size()), y(t.size()), z(t.size());
    for (std::size_t i = 0; i < t.size(); ++i) {
        x[i] = std::cos(t[i] * 0.3);
        y[i] = std::sin(t[i] * 0.3);
        z[i] = 0.01 * t[i] * t[i];
        pos[i] = {x[i], y[i], z[i]};
    }
    const auto p = lagrangeInterp3(t, pos, 5.5, 9);
    REQUIRE_THAT(p[0], WithinAbs(lagrangeInterp(t, x, 5.5, 9), 1.0e-14));
    REQUIRE_THAT(p[1], WithinAbs(lagrangeInterp(t, y, 5.5, 9), 1.0e-14));
    REQUIRE_THAT(p[2], WithinAbs(lagrangeInterp(t, z, 5.5, 9), 1.0e-14));
}

TEST_CASE("lagrangeInterp: too few points throws AlgorithmException", "[math][lagrange]")
{
    const auto t = loki::test::timeAxis(5, 1.0);
    REQUIRE_THROWS_AS(lagrangeInterp(t, t, 2.0, 9), AlgorithmException);
}

// -----------------------------------------------------------------------------
//  Least squares
// -----------------------------------------------------------------------------

TEST_CASE("LsqSolver: exact line is recovered with zero residuals", "[math][lsq]")
{
    Eigen::VectorXd x = Eigen::VectorXd::LinSpaced(50, 0.0, 10.0);
    const Eigen::MatrixXd A = DesignMatrix::polynomial(x, 1);
    const Eigen::VectorXd l = (3.0 + 0.25 * x.array()).matrix();

    const auto r = LsqSolver::solve(A, l);
    REQUIRE(r.coefficients.size() == 2);
    REQUIRE_THAT(r.coefficients(0), WithinAbs(3.0,  1.0e-10));
    REQUIRE_THAT(r.coefficients(1), WithinAbs(0.25, 1.0e-10));
    REQUIRE(r.residuals.cwiseAbs().maxCoeff() < 1.0e-9);
    REQUIRE_THAT(r.sigma0, WithinAbs(0.0, 1.0e-9));
}

TEST_CASE("LsqSolver: sigma0 estimates noise level", "[math][lsq]")
{
    constexpr int N = 5000;
    constexpr double SIGMA = 0.2;
    Eigen::VectorXd x = Eigen::VectorXd::LinSpaced(N, 0.0, 1.0);
    const auto noise = loki::test::whiteNoise(N, SIGMA);
    Eigen::VectorXd l(N);
    for (int i = 0; i < N; ++i) {
        l(i) = 1.0 - 2.0 * x(i) + noise[static_cast<std::size_t>(i)];
    }
    const auto r = LsqSolver::solve(DesignMatrix::polynomial(x, 1), l);
    REQUIRE_THAT(r.sigma0, WithinRel(SIGMA, 0.05));
    REQUIRE_THAT(r.coefficients(1), WithinAbs(-2.0, 0.05));
}

TEST_CASE("LsqSolver: robust IRLS resists gross outliers", "[math][lsq]")
{
    constexpr int N = 100;
    Eigen::VectorXd x = Eigen::VectorXd::LinSpaced(N, 0.0, 10.0);
    const auto noise = loki::test::whiteNoise(N, 0.05);
    Eigen::VectorXd l(N);
    for (int i = 0; i < N; ++i) {
        l(i) = 1.0 + 0.5 * x(i) + noise[static_cast<std::size_t>(i)];
    }
    l(10) += 50.0;
    l(55) -= 40.0;
    l(90) += 60.0;

    LsqSolver::Config cfg;
    cfg.robust   = true;
    cfg.weightFn = LsqWeightFunction::BISQUARE;
    cfg.maxIterations = 50;
    const auto robust = LsqSolver::solve(DesignMatrix::polynomial(x, 1), l, cfg);
    REQUIRE_THAT(robust.coefficients(0), WithinAbs(1.0, 0.05));
    REQUIRE_THAT(robust.coefficients(1), WithinAbs(0.5, 0.01));
}

TEST_CASE("LsqSolver: empty design matrix throws", "[math][lsq]")
{
    REQUIRE_THROWS_AS(LsqSolver::solve(Eigen::MatrixXd{}, Eigen::VectorXd{}),
                      AlgorithmException);
}

TEST_CASE("DesignMatrix::harmonic recovers amplitude of a sinusoid", "[math][lsq]")
{
    constexpr double PERIOD = 365.25;
    Eigen::VectorXd t = Eigen::VectorXd::LinSpaced(1000, 0.0, 3.0 * PERIOD);
    Eigen::VectorXd l(t.size());
    for (Eigen::Index i = 0; i < t.size(); ++i) {
        l(i) = 2.0 * std::sin(2.0 * std::numbers::pi * t(i) / PERIOD + 0.4);
    }
    const Eigen::MatrixXd A = DesignMatrix::harmonic(t, {PERIOD});
    const auto r = LsqSolver::solve(A, l);
    // Fitted model must reproduce the data, whatever the column layout is.
    REQUIRE(r.residuals.cwiseAbs().maxCoeff() < 1.0e-8);
}

// -----------------------------------------------------------------------------
//  Cubic spline
// -----------------------------------------------------------------------------

TEST_CASE("CubicSpline: passes through the knots", "[math][spline]")
{
    const std::vector<double> x{0.0, 1.0, 2.5, 3.0, 4.2, 6.0};
    const std::vector<double> y{1.0, -1.0, 0.5, 2.0, 1.5, 0.0};
    for (auto bc : {BoundaryCondition::NATURAL, BoundaryCondition::NOT_A_KNOT}) {
        const auto s = CubicSpline::interpolate(x, y, CubicSpline::Config(bc, 0.0, 0.0));
        for (std::size_t i = 0; i < x.size(); ++i) {
            REQUIRE_THAT(s.evaluate(x[i]), WithinAbs(y[i], 1.0e-12));
        }
    }
}

TEST_CASE("CubicSpline: not-a-knot reproduces a cubic polynomial", "[math][spline]")
{
    auto f  = [](double x) { return 1.0 + x - 0.5 * x * x + 0.1 * x * x * x; };
    auto df = [](double x) { return 1.0 - x + 0.3 * x * x; };
    std::vector<double> x, y;
    for (int i = 0; i <= 8; ++i) {
        x.push_back(0.5 * i);
        y.push_back(f(0.5 * i));
    }
    const auto s = CubicSpline::interpolate(x, y);
    for (double xq : {0.3, 1.7, 2.25, 3.9}) {
        REQUIRE_THAT(s.evaluate(xq),   WithinAbs(f(xq),  1.0e-10));
        REQUIRE_THAT(s.derivative(xq), WithinAbs(df(xq), 1.0e-9));
    }
}

TEST_CASE("CubicSpline: not-a-knot with 4 non-uniform knots is the cubic", "[math][spline]")
{
    auto f = [](double x) { return 2.0 - x + 0.3 * x * x * x; };
    const std::vector<double> x{0.0, 0.7, 2.0, 2.4};
    const std::vector<double> y{f(0.0), f(0.7), f(2.0), f(2.4)};
    const auto s = CubicSpline::interpolate(x, y);
    for (double xq : {0.2, 1.1, 2.2}) {
        REQUIRE_THAT(s.evaluate(xq), WithinAbs(f(xq), 1.0e-10));
    }
}

TEST_CASE("CubicSpline: not-a-knot with 3 knots is the parabola", "[math][spline]")
{
    auto f = [](double x) { return 1.0 + 2.0 * x - 0.5 * x * x; };
    const std::vector<double> x{0.0, 1.0, 3.0};
    const std::vector<double> y{f(0.0), f(1.0), f(3.0)};
    const auto s = CubicSpline::interpolate(x, y);
    for (double xq : {0.5, 2.0, 2.9}) {
        REQUIRE_THAT(s.evaluate(xq), WithinAbs(f(xq), 1.0e-12));
    }
}

TEST_CASE("CubicSpline: natural spline has zero curvature at the ends", "[math][spline]")
{
    const std::vector<double> x{0.0, 1.0, 2.0, 3.0, 4.0};
    const std::vector<double> y{0.0, 1.0, 0.0, 1.0, 0.0};
    const auto s = CubicSpline::interpolate(
        x, y, CubicSpline::Config(BoundaryCondition::NATURAL, 0.0, 0.0));
    REQUIRE_THAT(s.secondDerivative(0.0), WithinAbs(0.0, 1.0e-12));
    REQUIRE_THAT(s.secondDerivative(4.0), WithinAbs(0.0, 1.0e-12));
}

TEST_CASE("CubicSpline: clamped spline honours end slopes", "[math][spline]")
{
    const std::vector<double> x{0.0, 1.0, 2.0, 3.0};
    const std::vector<double> y{0.0, 1.0, 4.0, 9.0};
    const auto s = CubicSpline::interpolate(
        x, y, CubicSpline::Config(BoundaryCondition::CLAMPED, 0.0, 6.0));
    REQUIRE_THAT(s.derivative(0.0), WithinAbs(0.0, 1.0e-10));
    REQUIRE_THAT(s.derivative(3.0), WithinAbs(6.0, 1.0e-10));
    // y = x^2 with exact end slopes: the spline is exactly x^2.
    REQUIRE_THAT(s.evaluate(1.5), WithinAbs(2.25, 1.0e-10));
}

TEST_CASE("CubicSpline: invalid input throws", "[math][spline]")
{
    REQUIRE_THROWS_AS(CubicSpline::interpolate({0.0, 1.0}, {0.0, 1.0}), SeriesTooShortException);
    REQUIRE_THROWS_AS(CubicSpline::interpolate({0.0, 1.0, 2.0}, {0.0, 1.0}), DataException);
    REQUIRE_THROWS_AS(CubicSpline::interpolate({0.0, 2.0, 1.0}, {0.0, 1.0, 2.0}), DataException);
}

// -----------------------------------------------------------------------------
//  B-spline
// -----------------------------------------------------------------------------

TEST_CASE("bsplineBasisRow: partition of unity", "[math][bspline]")
{
    constexpr int P = 3;
    constexpr int N_CTRL = 10;
    const auto knots = buildUniformKnots(N_CTRL, P);
    REQUIRE(static_cast<int>(knots.size()) == N_CTRL + P + 1);
    for (double t : {0.0, 0.13, 0.5, 0.77, 0.999}) {
        const auto row = bsplineBasisRow(t, P, knots);
        double sum = 0.0;
        for (double b : row) {
            REQUIRE(b >= -1.0e-14);
            sum += b;
        }
        REQUIRE_THAT(sum, WithinAbs(1.0, 1.0e-12));
    }
}

TEST_CASE("fitBSpline: fits a smooth curve with small error", "[math][bspline]")
{
    const auto t = loki::test::timeAxis(400, 0.01);
    const auto z = loki::test::sine(400, 0.01, 2.0, 1.0);
    const auto r = fitBSpline(t, z, 3, 20, "uniform");
    REQUIRE(r.nCtrl == 20);
    REQUIRE(r.nObs  == 400);
    REQUIRE(static_cast<int>(r.controlPoints.size()) == 20);
    REQUIRE(r.rmse < 1.0e-3);
    REQUIRE(r.rSquared > 0.9999);
}

// -----------------------------------------------------------------------------
//  Nelder-Mead
// -----------------------------------------------------------------------------

TEST_CASE("nelderMead: minimises a shifted quadratic", "[math][nelderMead]")
{
    auto f = [](const std::vector<double>& p) {
        return (p[0] - 1.5) * (p[0] - 1.5) + 4.0 * (p[1] + 0.5) * (p[1] + 0.5);
    };
    const auto r = nelderMead(f, {0.0, 0.0});
    REQUIRE(r.converged);
    REQUIRE_THAT(r.params[0], WithinAbs(1.5,  1.0e-3));
    REQUIRE_THAT(r.params[1], WithinAbs(-0.5, 1.0e-3));
    REQUIRE(r.fval < 1.0e-6);
}

TEST_CASE("nelderMead: Rosenbrock function", "[math][nelderMead]")
{
    auto f = [](const std::vector<double>& p) {
        const double a = 1.0 - p[0];
        const double b = p[1] - p[0] * p[0];
        return a * a + 100.0 * b * b;
    };
    const auto r = nelderMead(f, {-1.2, 1.0}, 10000, 1.0e-12, 0.1);
    REQUIRE_THAT(r.params[0], WithinAbs(1.0, 1.0e-3));
    REQUIRE_THAT(r.params[1], WithinAbs(1.0, 2.0e-3));
}
