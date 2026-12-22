#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <loki/math/krigingTypes.hpp>
#include <loki/math/krigingVariogram.hpp>
#include <loki/math/naturalNeighbor.hpp>
#include <loki/math/ordinaryKriging.hpp>
#include <loki/math/rbf.hpp>
#include <loki/math/spatialTypes.hpp>
#include <loki/math/spatialVariogram.hpp>
#include <loki/core/exceptions.hpp>
#include <loki/math/krigingConfig.hpp>

#include <loki_test/synthetic.hpp>

#include <cmath>
#include <vector>

using namespace loki;
using namespace loki::math;
using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinRel;

namespace {

// Irregular but deterministic 2-D scatter in [0, 10] x [0, 10].
std::vector<SpatialPoint> scatter(double (*f)(double, double), int n = 60)
{
    const auto u = loki::test::uniform01(static_cast<std::size_t>(2 * n), 77U);
    std::vector<SpatialPoint> pts;
    for (int i = 0; i < n; ++i) {
        const double x = 10.0 * u[static_cast<std::size_t>(2 * i)];
        const double y = 10.0 * u[static_cast<std::size_t>(2 * i + 1)];
        pts.push_back({x, y, f(x, y)});
    }
    // Corners make the convex hull the whole square.
    for (auto [x, y] : {std::pair{0.0, 0.0}, {10.0, 0.0}, {0.0, 10.0}, {10.0, 10.0}}) {
        pts.push_back({x, y, f(x, y)});
    }
    return pts;
}

double plane(double x, double y) { return 2.0 + 0.5 * x - 0.3 * y; }
double smooth(double x, double y) { return std::sin(0.4 * x) * std::cos(0.3 * y); }

VariogramFitResult sphericalModel(double sill, double range)
{
    return VariogramFitResult{"spherical", 0.0, sill, range, 0.0, true};
}

} // namespace

// -----------------------------------------------------------------------------
//  Variogram models
// -----------------------------------------------------------------------------

TEST_CASE("Variogram models: zero at origin, sill beyond range", "[kriging][variogram]")
{
    REQUIRE_THAT(variogramSpherical(0.0, 0.1, 1.0, 5.0), WithinAbs(0.0, 1.0e-15));
    REQUIRE_THAT(variogramSpherical(5.0, 0.1, 1.0, 5.0), WithinAbs(1.0, 1.0e-12));
    REQUIRE_THAT(variogramSpherical(9.0, 0.1, 1.0, 5.0), WithinAbs(1.0, 1.0e-12));
    // Spherical at h = range/2: nugget + partial * (0.75 - 0.0625).
    REQUIRE_THAT(variogramSpherical(2.5, 0.1, 1.0, 5.0), WithinAbs(0.1 + 0.9 * 0.6875, 1.0e-12));
    REQUIRE_THAT(variogramExponential(2.0, 0.0, 1.0, 2.0), WithinAbs(1.0 - std::exp(-1.0), 1.0e-12));
    REQUIRE_THAT(variogramGaussian(2.0, 0.0, 1.0, 2.0),    WithinAbs(1.0 - std::exp(-1.0), 1.0e-12));
}

TEST_CASE("Variogram models are non-decreasing", "[kriging][variogram]")
{
    double prevS = 0.0, prevE = 0.0, prevG = 0.0;
    for (double h = 0.1; h < 20.0; h += 0.1) {
        const double s = variogramSpherical(h, 0.2, 2.0, 6.0);
        const double e = variogramExponential(h, 0.2, 2.0, 6.0);
        const double g = variogramGaussian(h, 0.2, 2.0, 6.0);
        REQUIRE(s >= prevS - 1.0e-15);
        REQUIRE(e >= prevE - 1.0e-15);
        REQUIRE(g >= prevG - 1.0e-15);
        prevS = s; prevE = e; prevG = g;
    }
}

TEST_CASE("variogramEval dispatches on the model name", "[kriging][variogram]")
{
    const auto fit = sphericalModel(1.5, 4.0);
    REQUIRE_THAT(variogramEval(2.0, fit), WithinAbs(variogramSpherical(2.0, 0.0, 1.5, 4.0), 1.0e-15));
}

TEST_CASE("computeSpatialVariogram: white noise gives a flat variogram near 2 * var / 2", "[kriging][variogram]")
{
    const auto noise = loki::test::whiteNoise(400, 1.0, 9U);
    const auto u = loki::test::uniform01(800, 10U);
    std::vector<SpatialPoint> pts;
    for (std::size_t i = 0; i < 400; ++i) {
        pts.push_back({100.0 * u[2 * i], 100.0 * u[2 * i + 1], noise[i]});
    }
    const auto v = computeSpatialVariogram(pts, 10, 50.0);
    REQUIRE_FALSE(v.empty());
    for (const auto& p : v) {
        if (p.count < 200) continue;
        // Semi-variance of independent N(0,1) values is 1.
        REQUIRE_THAT(p.gamma, WithinAbs(1.0, 0.25));
    }
}

// -----------------------------------------------------------------------------
//  Ordinary kriging (temporal)
// -----------------------------------------------------------------------------

TEST_CASE("OrdinaryKriging: exact at observations without nugget", "[kriging][ok]")
{
    const auto y  = loki::test::sine(40, 1.0, 20.0, 1.0);
    const auto ts = loki::test::makeSeries(y);
    OrdinaryKriging ok(0.95);
    ok.fit(ts, sphericalModel(0.5, 15.0));

    for (std::size_t i : {0u, 7u, 20u, 39u}) {
        const auto p = ok.predictAt(ts[i].time.mjd());
        REQUIRE_THAT(p.value, WithinAbs(y[i], 1.0e-8));
        REQUIRE(p.variance < 1.0e-8);
    }
}

TEST_CASE("OrdinaryKriging: variance grows between and beyond observations", "[kriging][ok]")
{
    std::vector<double> y(20, 3.0);
    const auto ts = loki::test::makeSeries(y, 2.0);   // every 2 days
    OrdinaryKriging ok(0.95);
    ok.fit(ts, sphericalModel(1.0, 10.0));

    const double t0  = ts[10].time.mjd();
    const auto onObs = ok.predictAt(t0);
    const auto mid   = ok.predictAt(t0 + 1.0);
    const auto far   = ok.predictAt(ts[19].time.mjd() + 8.0);

    // Constant data: the estimate is the constant everywhere.
    REQUIRE_THAT(mid.value, WithinAbs(3.0, 1.0e-9));
    REQUIRE_THAT(far.value, WithinAbs(3.0, 1.0e-9));
    REQUIRE(onObs.variance < mid.variance);
    REQUIRE(mid.variance < far.variance);
    REQUIRE(mid.ciLower < mid.value);
    REQUIRE(mid.ciUpper > mid.value);
}

TEST_CASE("OrdinaryKriging: leave-one-out cross-validation", "[kriging][ok]")
{
    const auto y  = loki::test::sine(60, 1.0, 30.0, 1.0);
    const auto ts = loki::test::makeSeries(y);
    OrdinaryKriging ok(0.95);
    ok.fit(ts, sphericalModel(0.5, 20.0));
    const auto cv = ok.crossValidate(0.95);
    REQUIRE(cv.errors.size() == 60);
    REQUIRE(cv.rmse < 0.05);
}

// -----------------------------------------------------------------------------
//  RBF and natural neighbour
// -----------------------------------------------------------------------------

TEST_CASE("RBF thin plate spline interpolates the data points", "[spatial][rbf]")
{
    const auto pts = scatter(smooth);
    const auto fit = fitRbf(pts, RbfKernel::THIN_PLATE_SPLINE, 0.0);
    REQUIRE(fit.nPts == static_cast<int>(pts.size()));
    // fitRbf adds lambda = 1e-6*max|Phi| to the diagonal, so the fit is
    // exact only up to about 1e-5.
    for (std::size_t i = 0; i < pts.size(); i += 7) {
        REQUIRE_THAT(evalRbf(fit, pts, pts[i].x, pts[i].y), WithinAbs(pts[i].value, 1.0e-4));
    }
}

TEST_CASE("RBF thin plate spline reproduces a plane exactly", "[spatial][rbf]")
{
    const auto pts = scatter(plane);
    const auto fit = fitRbf(pts, RbfKernel::THIN_PLATE_SPLINE, 0.0);
    for (auto [x, y] : {std::pair{2.5, 7.5}, {5.0, 5.0}, {9.1, 0.4}}) {
        REQUIRE_THAT(evalRbf(fit, pts, x, y), WithinAbs(plane(x, y), 1.0e-6));
    }
}

TEST_CASE("RBF multiquadric kernel approximates a smooth field", "[spatial][rbf]")
{
    const auto pts = scatter(smooth, 150);
    const auto fit = fitRbf(pts, RbfKernel::MULTIQUADRIC, 1.0);
    REQUIRE_THAT(evalRbf(fit, pts, 5.0, 5.0), WithinAbs(smooth(5.0, 5.0), 0.02));
}

TEST_CASE("parseRbfKernel accepts known names and rejects others", "[spatial][rbf]")
{
    REQUIRE(parseRbfKernel("thin_plate_spline") == RbfKernel::THIN_PLATE_SPLINE);
    REQUIRE_THROWS_AS(parseRbfKernel("no_such_kernel"), ConfigException);
}

TEST_CASE("NaturalNeighbor: exact at data points and linear precision", "[spatial][nn]")
{
    const auto pts = scatter(plane);
    const NaturalNeighborInterpolator nn(pts);
    for (std::size_t i = 0; i < pts.size(); i += 5) {
        REQUIRE_THAT(nn.interpolate(pts[i].x, pts[i].y), WithinAbs(pts[i].value, 1.0e-9));
    }
    // Sibson coordinates reproduce linear functions inside the convex hull.
    for (auto [x, y] : {std::pair{2.5, 7.5}, {5.0, 5.0}, {9.1, 0.4}}) {
        REQUIRE_THAT(nn.interpolate(x, y), WithinAbs(plane(x, y), 1.0e-6));
    }
}

TEST_CASE("buildDelaunay: triangle count of a planar triangulation", "[spatial][nn]")
{
    // n points with h on the convex hull: 2n - 2 - h triangles.
    const auto pts = scatter(plane, 30);      // 34 points, the 4 corners are the hull
    const auto tri = buildDelaunay(pts);
    int real = 0;
    for (std::size_t t = 0; t < tri.triangles.size(); ++t) {
        if (!tri.isSuperTriangle(static_cast<int>(t))) ++real;
    }
    const int n = static_cast<int>(pts.size());
    REQUIRE(real == 2 * n - 2 - 4);
}
