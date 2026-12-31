#pragma once

#include <Eigen/Dense>

#include <cstddef>

/**
 * @file networkTests.hpp
 * @brief Tests of measurements shared by the network adjustments (internal).
 */
namespace loki::geodesy {

/// Smaller redundancy means that nothing checks the measurement.
inline constexpr double MIN_REDUNDANCY = 1.0e-9;

/**
 * @brief Chance of such a correction without a gross error, NaN if it cannot be tested.
 * @param statistic  v' * Qv^-1 * v of the measurement, a priori variance.
 * @param dimension  Number of its components.
 * @param vTPv       Of the whole adjustment.
 * @param dof        Of the whole adjustment.
 * @param aPosteriori True = the variance is estimated from the other measurements (F test),
 *                    false = it is known (chi-square test).
 */
[[nodiscard]] double correctionPValue(double statistic, int dimension, double vTPv, int dof,
                                      bool aPosteriori);

/// @brief Non-centrality of a chi-square test that finds an error with the given probability.
[[nodiscard]] double noncentrality(double significance, double power, int dimension);

/**
 * @brief Marks measurements that are checked only together with a suspicious one.
 * @param count       Number of measurements.
 * @param residual    residual(i) returns a reference with the members suspicious and group.
 * @param inseparable inseparable(i, k) is true when the corrections are fully correlated.
 */
template <typename Residual, typename Inseparable>
void markGroups(std::size_t count, Residual residual, Inseparable inseparable)
{
    std::size_t groups = 0;
    for (std::size_t i = 0; i < count; ++i) {
        auto& first = residual(i);
        if (!first.suspicious || first.group != 0) continue;
        for (std::size_t k = 0; k < count; ++k) {
            if (k == i || !inseparable(i, k)) continue;
            // The p-values are equal up to rounding, the other one may be just above the limit.
            if (first.group == 0) first.group = ++groups;
            residual(k).group      = first.group;
            residual(k).suspicious = true;
        }
    }
}

} // namespace loki::geodesy
