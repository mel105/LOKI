#pragma once

#include <Eigen/Dense>

#include <cstddef>
#include <vector>

namespace loki::gnss {

/**
 * @brief Settings of findWrongValues().
 */
struct WrongValueSearch {
    int         degree{3};              ///< Of the polynomial through the neighbours.
    int         neighbours{8};          ///< Count of the nearest values used, more than degree + 1.
    double      limit{1.0};             ///< Smallest error that is found, in units of the values.
    double      maxSpan{0.0};           ///< Longest time covered by the neighbours, 0 = any.
    std::size_t maxCount{20};           ///< The search ends after so many wrong values.
};

/// @brief Value that does not fit its neighbours.
struct WrongValue {
    std::size_t     index{0};
    Eigen::Vector3d error{Eigen::Vector3d::Zero()};     ///< Value minus the one expected from the neighbours.
};

/**
 * @brief Finds single wrong values in a smooth series.
 *
 * Every value is compared with a polynomial fitted to its nearest neighbours. The worst value
 * is left out and the search goes on without it. An error at the ends of the series is found
 * only when it is several times larger than the limit, because nothing holds the polynomial there.
 *
 * @param times   Increasing times.
 * @param values  Values at these times.
 * @return        Wrong values in the order of time.
 */
std::vector<WrongValue> findWrongValues(const std::vector<double>& times, const std::vector<Eigen::Vector3d>& values,
                                        const WrongValueSearch& search);

/// @brief The most common difference of two neighbouring times, rounded to 1 ms; 0 for less than two times.
double commonInterval(const std::vector<double>& times);

/// @brief Middle value, NaN without values.
double medianOf(std::vector<double> values);

} // namespace loki::gnss
