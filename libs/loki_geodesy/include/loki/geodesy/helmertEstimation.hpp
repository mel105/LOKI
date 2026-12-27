#pragma once

#include <Eigen/Dense>

#include <array>
#include <string>
#include <vector>

namespace loki::geodesy {

/// @brief Point with Cartesian coordinates in both systems.
struct IdenticalPoint {
    std::string     id;
    Eigen::Vector3d source;            ///< [m]
    Eigen::Vector3d target;            ///< [m]
    Eigen::Matrix3d sourceCovariance;  ///< [m^2], zero = exact coordinates.
    Eigen::Matrix3d targetCovariance;  ///< [m^2], zero = exact coordinates.
};

/// @brief Number of parameters: three shifts, three rotations and the scale.
inline constexpr int HELMERT_PARAMETERS = 7;

/// @brief Covariance of the parameters in the order TX, TY, TZ, RX, RY, RZ, scale.
using HelmertCovariance = Eigen::Matrix<double, HELMERT_PARAMETERS, HELMERT_PARAMETERS>;

/// @brief What to estimate and how to test it.
struct HelmertSettings {
    /// Estimated parameters TX, TY, TZ, RX, RY, RZ, scale. The others stay zero.
    std::array<bool, HELMERT_PARAMETERS> estimated{true, true, true, true, true, true, true};
    bool   knownAccuracy{true};      ///< False = the points have no accuracy, all weigh the same.
    bool   scaleBySigma0{true};      ///< Multiply the accuracy by the estimated sigma0.
    bool   removeOutliers{false};    ///< Leave out points that fail the test, one after another.
    double significance{0.001};      ///< Of the test of one point.
};

/**
 * @brief Similarity transformation target = translation + (1 + scale) * R * source.
 *
 * R = Rz(rz) * Ry(ry) * Rx(rx), a positive angle turns the point counter-clockwise when
 * looking against the axis (position vector convention). The coordinate frame convention
 * has the same matrix with all three angles of the opposite sign.
 */
struct SimilarityTransform {
    Eigen::Vector3d translation{Eigen::Vector3d::Zero()};  ///< [m]
    Eigen::Vector3d rotation   {Eigen::Vector3d::Zero()};  ///< About X, Y, Z [rad].
    double          scale      {0.0};                      ///< Scale minus one.

    /// @brief Matrix (1 + scale) * R.
    [[nodiscard]] Eigen::Matrix3d matrix() const;

    /// @brief Transformed point.
    [[nodiscard]] Eigen::Vector3d apply(const Eigen::Vector3d& source) const;
};

/// @brief Fit of one identical point.
struct HelmertResidual {
    Eigen::Vector3d residual;          ///< Target minus transformed source [m].
    Eigen::Matrix3d covariance;        ///< Of the residual [m^2].
    double          redundancy{0.0};   ///< Share of an error seen in the residual, 0 - 1.
    double          statistic{0.0};    ///< Squared weighted residual; NaN = cannot be tested.
    double          pValue{1.0};       ///< Of the test for a gross error; NaN = cannot be tested.
    bool            used{true};        ///< False = left out as an outlier.
    bool            suspicious{false}; ///< pValue below the significance level.
};

/// @brief Result of estimateHelmert().
struct HelmertEstimate {
    SimilarityTransform transform;
    HelmertCovariance   covariance{HelmertCovariance::Zero()};  ///< [m, rad, 1]; zero if fixed.
    Eigen::Vector3d     centroid{Eigen::Vector3d::Zero()};      ///< Of the used source points [m].
    Eigen::Vector3d     centroidShift{Eigen::Vector3d::Zero()}; ///< Transformed minus source there.
    Eigen::Matrix3d     centroidCovariance{Eigen::Matrix3d::Zero()};  ///< Of centroidShift [m^2].
    double              sigma0{0.0};        ///< A posteriori; NaN without redundancy.
    double              varianceFactor{1.0};///< The covariances were multiplied by this.
    double              globalPValue{1.0};  ///< Test that sigma0 is 1; NaN if there is none.
    int                 dof{0};
    int                 iterations{0};
    std::vector<HelmertResidual> points;    ///< One for each identical point, same order.

    /**
     * @brief Covariance of a point transformed with the estimated parameters.
     * @param source           Point that was not used for the estimation.
     * @param sourceCovariance Its accuracy [m^2].
     */
    [[nodiscard]] Eigen::Matrix3d transformedCovariance(
        const Eigen::Vector3d& source, const Eigen::Matrix3d& sourceCovariance) const;

private:
    friend HelmertEstimate estimateHelmert(const std::vector<IdenticalPoint>&,
                                           const HelmertSettings&);
    /// Parameters with the shifts at the centroid: numerically safe for a small network.
    HelmertCovariance m_reducedCovariance{HelmertCovariance::Zero()};
    Eigen::Matrix3d   m_basePoints{Eigen::Matrix3d::Zero()};
};

/**
 * @brief Estimates a similarity transformation from identical points.
 *
 * Least squares with errors in both systems (Gauss-Helmert model), iterated from a closed
 * solution, so rotations may be of any size.
 *
 * A point is tested for a gross error in its three coordinates: with sigma0 from the other
 * points (F test), or with the given accuracy (chi-square test) if scaleBySigma0 is false.
 *
 * @param points   Identical points; at least 3 not on one line for all seven parameters.
 * @param settings Estimated parameters and tests.
 * @throws DataException            for too few points, or a point exact in both systems.
 * @throws SingularMatrixException  if the points do not determine the parameters.
 * @throws ConvergenceException     if the iterations do not converge.
 */
[[nodiscard]] HelmertEstimate estimateHelmert(const std::vector<IdenticalPoint>& points,
                                              const HelmertSettings&             settings);

} // namespace loki::geodesy
