#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <loki/core/exceptions.hpp>
#include <loki/math/scatterSurface.hpp>

#include <cmath>

using namespace loki;
using namespace loki::math;
using Catch::Matchers::WithinAbs;

namespace {

std::vector<SurfacePoint> points()
{
    std::vector<SurfacePoint> out;
    for (std::size_t i = 0; i < 24; ++i) {
        const double x = 100.0 * std::fmod(0.61803 * static_cast<double>(i), 1.0);
        const double y = 100.0 * std::fmod(0.41421 * static_cast<double>(i), 1.0);
        out.push_back({x, y, 3.0 + 0.1 * x + std::sin(0.05 * y), i % 4});
    }
    return out;
}

SurfaceModel model(SurfaceKernel kernel, double noise, double sill = 2.0)
{
    SurfaceModel m;
    m.kernel = kernel;
    m.sill   = sill;
    m.range  = 60.0;
    m.noise  = noise;
    m.slope  = true;
    return m;
}

} // namespace

TEST_CASE("ScatterSurface: goes through exact values and keeps a plane", "[core][math]")
{
    for (const auto kernel : {SurfaceKernel::EXPONENTIAL, SurfaceKernel::THIN_PLATE}) {
        const ScatterSurface s(points(), model(kernel, 0.0));
        for (const auto& p : points()) CHECK_THAT(s.valueAt(p.x, p.y), WithinAbs(p.value, 1e-9));
        auto plane = points();
        for (auto& p : plane) p.value = 5.0 - 0.3 * p.x + 0.2 * p.y;
        const ScatterSurface flat(plane, model(kernel, 0.5));
        CHECK_THAT(flat.valueAt(250.0, -80.0), WithinAbs(5.0 - 75.0 - 16.0, 1e-8));
    }
}

TEST_CASE("ScatterSurface: groups left out equal a new solution without them", "[core][math]")
{
    for (const auto kernel : {SurfaceKernel::EXPONENTIAL, SurfaceKernel::THIN_PLATE}) {
        const auto all    = points();
        // The smoothing of THIN_PLATE depends on the size of the area, which is another one without a group.
        const auto m      = model(kernel, kernel == SurfaceKernel::THIN_PLATE ? 0.0 : 0.1);
        const auto values = ScatterSurface(all, m).withoutGroups();
        for (std::size_t g = 0; g < 4; ++g) {
            std::vector<SurfacePoint> others;
            for (const auto& p : all)
                if (p.group != g) others.push_back(p);
            const ScatterSurface s(others, m);
            for (std::size_t i = 0; i < all.size(); ++i)
                if (all[i].group == g) CHECK_THAT(values[i], WithinAbs(s.valueAt(all[i].x, all[i].y), 1e-8));
        }
    }
}

TEST_CASE("ScatterSurface: variance of kriging", "[core][math]")
{
    const ScatterSurface exact(points(), model(SurfaceKernel::EXPONENTIAL, 0.0));
    const auto           p = points()[5];
    CHECK_THAT(exact.at(p.x, p.y).variance, WithinAbs(0.0, 1e-9));
    CHECK(exact.at(300.0, 300.0).variance > 2.0);
    // Ten times larger variances change nothing in the values and ten times the variance.
    const ScatterSurface a(points(), model(SurfaceKernel::EXPONENTIAL, 0.1)), b(points(), model(SurfaceKernel::EXPONENTIAL, 1.0, 20.0));
    CHECK_THAT(b.at(33.0, 44.0).value, WithinAbs(a.at(33.0, 44.0).value, 1e-9));
    CHECK_THAT(b.at(33.0, 44.0).variance, WithinAbs(10.0 * a.at(33.0, 44.0).variance, 1e-9));
    CHECK(std::isnan(ScatterSurface(points(), model(SurfaceKernel::THIN_PLATE, 0.1)).at(1.0, 1.0).variance));
}

TEST_CASE("ScatterSurface: wrong input", "[core][math]")
{
    auto two = points();
    two.resize(2);
    CHECK_THROWS_AS(ScatterSurface(two, model(SurfaceKernel::EXPONENTIAL, 0.1)), DataException);
    CHECK_THROWS_AS(ScatterSurface(points(), model(SurfaceKernel::EXPONENTIAL, -0.1)), DataException);
    CHECK_THROWS_AS(ScatterSurface(points(), model(SurfaceKernel::EXPONENTIAL, 0.1, 0.0)), DataException);
    auto line = points();
    for (auto& p : line) p.y = 2.0 * p.x;
    CHECK_THROWS_AS(ScatterSurface(line, model(SurfaceKernel::EXPONENTIAL, 0.1)), SingularMatrixException);
    auto twice = points();
    twice.push_back(twice.front());
    CHECK_THROWS_AS(ScatterSurface(twice, model(SurfaceKernel::EXPONENTIAL, 0.0)), SingularMatrixException);
}
