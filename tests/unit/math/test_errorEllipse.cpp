#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <loki/core/exceptions.hpp>
#include <loki/math/errorEllipse.hpp>

#include <cmath>
#include <numbers>

using namespace loki::math;
using Catch::Matchers::WithinAbs;

namespace {

constexpr double PI  = std::numbers::pi;
constexpr double TOL = 1.0e-12;

/// Covariance of an ellipse with semi-axes a, b and the major axis at angle t.
Eigen::Matrix2d covarianceOf(double a, double b, double t)
{
    Eigen::Matrix2d R;
    R << std::cos(t), -std::sin(t), std::sin(t), std::cos(t);
    return R * Eigen::Vector2d(a * a, b * b).asDiagonal() * R.transpose();
}

} // namespace

TEST_CASE("errorEllipse: recovers axes and direction", "[math][ellipse]")
{
    for (const double deg : {-80.0, -45.0, 0.0, 30.0, 89.0}) {
        const double       t = deg * PI / 180.0;
        const ErrorEllipse e = errorEllipse(covarianceOf(5.0, 2.0, t));
        CHECK_THAT(e.a, WithinAbs(5.0, TOL));
        CHECK_THAT(e.b, WithinAbs(2.0, TOL));
        CHECK_THAT(e.angleRad, WithinAbs(t, TOL));
    }
}

TEST_CASE("errorEllipse: line and invalid matrices", "[math][ellipse]")
{
    const ErrorEllipse line = errorEllipse(covarianceOf(3.0, 0.0, 0.5));
    CHECK_THAT(line.a, WithinAbs(3.0, TOL));
    CHECK_THAT(line.b, WithinAbs(0.0, 1.0e-6));

    Eigen::Matrix2d bad;
    bad << 1.0, 2.0, 2.0, 1.0;
    CHECK_THROWS_AS(errorEllipse(bad), loki::DataException);
}

TEST_CASE("confidenceScale: table values of the chi-square distribution", "[math][ellipse]")
{
    CHECK_THAT(confidenceScale(0.95, 1), WithinAbs(1.959964, 1.0e-5));
    CHECK_THAT(confidenceScale(0.95, 2), WithinAbs(std::sqrt(-2.0 * std::log(0.05)), 1.0e-8));
    CHECK_THAT(confidenceScale(0.95, 3), WithinAbs(2.795483, 1.0e-5));
    CHECK_THROWS_AS(confidenceScale(1.0, 2), loki::ConfigException);
    CHECK_THROWS_AS(confidenceScale(0.95, 0), loki::ConfigException);
}

TEST_CASE("helmertRadius: touches the ellipse at its axes, elsewhere outside", "[math][ellipse]")
{
    const double          t   = 0.4;
    const Eigen::Matrix2d cov = covarianceOf(5.0, 2.0, t);
    CHECK_THAT(helmertRadius(cov, t), WithinAbs(5.0, TOL));
    CHECK_THAT(helmertRadius(cov, t + PI / 2.0), WithinAbs(2.0, TOL));

    for (double u = 0.05; u < PI / 2.0; u += 0.1) {
        const double ellipse = 1.0 / std::hypot(std::cos(u) / 5.0, std::sin(u) / 2.0);
        CHECK(helmertRadius(cov, t + u) > ellipse);
    }
}
