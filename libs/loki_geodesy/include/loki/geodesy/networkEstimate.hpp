#pragma once

#include <Eigen/Dense>

#include <cstddef>
#include <optional>
#include <vector>

/**
 * @file networkEstimate.hpp
 * @brief Settings and results shared by the adjustments of networks in a plane and in space.
 */
namespace loki::geodesy {

/// @brief How a point enters the adjustment.
enum class NetworkPointRole {
    FIXED,          ///< Known coordinates that do not change.
    WEIGHTED,       ///< Known coordinates with an accuracy.
    NEW             ///< Unknown; the coordinates are approximate and may be missing.
};

/// @brief Settings of adjustHorizontal() and adjustSpatial().
struct NetworkSettings {
    bool   free{false};            ///< Free network: the shape comes only from the measurements.
    bool   estimateScale{false};   ///< Common scale of the distances.
    bool   scaleBySigma0{true};    ///< Accuracy multiplied by sigma0 (a posteriori).
    bool   removeOutliers{false};  ///< Leave out the worst measurement and repeat.
    double significance{0.001};    ///< Of the test of one measurement.
    double power{0.8};             ///< Probability of finding the smallest detectable error.
};

/**
 * @brief Adjusted value, test and reliability of a measurement; units as in the measurement.
 * @tparam D Number of coordinates of a point; single values use only the first component.
 */
template <int D>
struct NetworkResidual {
    using Vector = Eigen::Matrix<double, D, 1>;

    bool        used{true};
    int         dimension{1};
    Vector      correction{Vector::Zero()};        ///< Adjusted minus measured value.
    Vector      sigmaCorrection{Vector::Zero()};
    Vector      sigmaAdjusted{Vector::Zero()};
    double      redundancy{0.0};          ///< Share of an error that the correction shows.
    double      statistic{0.0};           ///< v' * Qv^-1 * v with the given accuracy.
    double      pValue{0.0};              ///< NaN = cannot be tested.
    Vector      grossError{Vector::Zero()};        ///< If only this value is wrong.
    double      detectable{0.0};          ///< Smallest error that the test finds, NaN = none.
    double      influence{0.0};           ///< Largest shift of a point by such an error [m].
    std::size_t influencePoint{0};        ///< The point that it moves most.
    bool        suspicious{false};
    /// Group (from 1) of suspicious values whose errors cannot be told apart, 0 = none.
    std::size_t group{0};
};

/**
 * @brief Result of an adjustment.
 * @tparam D Number of coordinates of a point.
 */
template <int D>
struct NetworkEstimate {
    static constexpr int DIMENSION = D;
    using Vector   = Eigen::Matrix<double, D, 1>;
    using Residual = NetworkResidual<D>;

    std::vector<Vector>   positions;       ///< Of all points [m].
    std::vector<Vector>   approximate;     ///< Before the adjustment [m].
    Eigen::MatrixXd       covariance;      ///< Of the coordinates of all points [m^2], Dn x Dn.
    std::vector<Residual> observations;
    /// Of the known points with an accuracy; indexed as the points, empty for the others.
    std::vector<std::optional<Residual>> known;
    std::vector<double>   orientations;    ///< Bearing of the zero of every set [rad].
    std::vector<double>   sigmaOrientations;
    double                scale{0.0};      ///< Measured distance = (1 + scale) * distance.
    double                sigmaScale{0.0};
    std::size_t           unknowns{0};
    int                   defect{0};       ///< Of a free network: missing shifts, rotations, scale.
    int                   dof{0};
    double                sigma0{0.0};           ///< NaN without redundancy.
    double                globalPValue{0.0};     ///< Two-sided chi-square test of sigma0.
    double                varianceFactor{1.0};   ///< The covariance was multiplied by it.
    int                   iterations{0};
};

} // namespace loki::geodesy
