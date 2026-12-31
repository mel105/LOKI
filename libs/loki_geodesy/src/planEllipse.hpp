#pragma once

#include <loki/math/errorEllipse.hpp>

#include <Eigen/Dense>

#include <cmath>
#include <limits>
#include <numbers>

/**
 * @file planEllipse.hpp
 * @brief Confidence ellipse of a point in a plane with bearings (internal).
 */
namespace loki::geodesy {

/// Confidence ellipse; the azimuth is a bearing of the major axis in [0, 180) degrees.
struct PlanEllipse {
    double a{std::numeric_limits<double>::quiet_NaN()};
    double b{std::numeric_limits<double>::quiet_NaN()};
    double azimuthRad{std::numeric_limits<double>::quiet_NaN()};
};

/// Ellipse that contains the point with the given probability; NaN for a zero covariance.
inline PlanEllipse planEllipse(const Eigen::Matrix2d& c, double confidence)
{
    if (!(c.trace() > 0.0)) return {};
    const loki::math::ErrorEllipse s = loki::math::errorEllipse(0.5 * (c + c.transpose()));
    const double k = loki::math::confidenceScale(confidence, 2);
    // The angle is from the first axis, a bearing from the second one.
    double azimuth = std::fmod(0.5 * std::numbers::pi - s.angleRad, std::numbers::pi);
    if (azimuth < 0.0) azimuth += std::numbers::pi;
    return {k * s.a, k * s.b, azimuth};
}

} // namespace loki::geodesy
