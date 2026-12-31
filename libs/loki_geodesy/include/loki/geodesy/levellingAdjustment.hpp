#pragma once

#include <Eigen/Dense>

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

/**
 * @file levellingAdjustment.hpp
 * @brief Least-squares adjustment of a levelling network by two independent methods.
 */
namespace loki::geodesy {

/// @brief Point of a levelling network.
struct LevellingPoint {
    std::string           id;
    std::optional<double> height;       ///< Known height [m].
    double                sigma{0.0};   ///< Of the known height [m], 0 = it does not change.
};

/// @brief Measured height difference: height(to) - height(from).
struct LevellingObservation {
    std::size_t from;                   ///< Index of the point.
    std::size_t to;
    double      difference;             ///< [m]
    double      sigma;                  ///< [m], positive.
};

/// @brief Settings of adjustLevelling().
struct LevellingSettings {
    bool   scaleBySigma0{true};         ///< Accuracy multiplied by sigma0 (a posteriori).
    bool   removeOutliers{false};       ///< Leave out the worst measurement and repeat.
    double significance{0.001};         ///< Of the test of one measurement.
};

/// @brief Part of a loop or line: one measurement and the direction in which it is passed.
struct LevellingStep {
    std::size_t observation;
    bool        forward;
};

/// @brief Closed loop of measurements, or a line between two known heights.
struct LevellingClosure {
    bool                       isLoop;
    std::size_t                start;       ///< First point, for a loop also the last one.
    std::size_t                end;
    std::vector<LevellingStep> steps;
    double                     closure;     ///< Measured minus correct value [m].
    double                     sigma;       ///< From the given accuracy [m].
};

/// @brief Adjusted value and test of a measurement or of a known height with an accuracy.
struct LevellingResidual {
    bool   used{true};
    double correction{0.0};             ///< Adjusted minus measured value [m].
    double sigmaCorrection{0.0};        ///< [m]
    double sigmaAdjusted{0.0};          ///< [m]
    double redundancy{0.0};             ///< Share of its error that the correction shows, 0 - 1.
    double statistic{0.0};              ///< Correction divided by its a priori accuracy.
    double pValue{0.0};                 ///< NaN = cannot be tested.
    double grossError{0.0};             ///< Estimated error if only this value is wrong [m].
    bool   suspicious{false};
    /// Group (from 1) of suspicious values whose errors cannot be told apart, 0 = none.
    std::size_t group{0};
};

/// @brief Agreement of the adjustment by unknown heights and by conditions.
struct LevellingComparison {
    std::size_t conditions{0};          ///< Loops and lines used as conditions.
    double      height{0.0};            ///< Largest difference of a height [m].
    double      correction{0.0};        ///< Largest difference of a correction [m].
    double      sigma{0.0};             ///< Largest difference of a sigma of an adjusted value [m].
};

/// @brief Result of adjustLevelling().
struct LevellingEstimate {
    Eigen::VectorXd heights;            ///< Of all points [m].
    Eigen::MatrixXd covariance;         ///< Of the heights [m^2], zero for the fixed ones.
    std::vector<LevellingResidual> observations;
    /// Of the known heights with an accuracy; indexed as the points, empty for the others.
    std::vector<std::optional<LevellingResidual>> benchmarks;
    std::size_t         unknowns{0};
    int                 dof{0};
    double              sigma0{0.0};          ///< NaN without redundancy.
    double              globalPValue{0.0};    ///< Two-sided chi-square test of sigma0.
    double              varianceFactor{1.0};  ///< The covariance was multiplied by it.
    LevellingComparison comparison{};
};

/**
 * @brief Independent closed loops and lines between known heights with their closures.
 *
 * The loops are as short as possible; the lines connect the known heights of each part of
 * the network. Together they are all conditions that the measurements must fulfil.
 *
 * @throws DataException for wrong indices, a sigma that is not positive or a measurement from
 *         a point to itself.
 */
[[nodiscard]] std::vector<LevellingClosure>
levellingClosures(const std::vector<LevellingPoint>&       points,
                  const std::vector<LevellingObservation>& observations);

/**
 * @brief Adjusts the network by unknown heights and checks it by an adjustment by conditions.
 *
 * Known heights with sigma 0 are fixed, those with a sigma are measurements too. With
 * removeOutliers the worst value is left out and the adjustment repeated. Suspicious values
 * that cannot be told apart (for example two parts of one line) are never left out.
 *
 * @throws DataException if a part of the network has no known height, no height is unknown, or
 *         for wrong input, see levellingClosures().
 */
[[nodiscard]] LevellingEstimate
adjustLevelling(const std::vector<LevellingPoint>&       points,
                const std::vector<LevellingObservation>& observations,
                const LevellingSettings&                 settings);

} // namespace loki::geodesy
