#pragma once

#include <Eigen/Dense>

#include <array>
#include <string>
#include <vector>

namespace loki::geodesy {

/// @brief Vector with two or three coordinates.
using CoordVector = Eigen::Matrix<double, Eigen::Dynamic, 1, 0, 3, 1>;

/// @brief Square matrix for two or three coordinates.
using CoordMatrix = Eigen::Matrix<double, Eigen::Dynamic, Eigen::Dynamic, 0, 3, 3>;

/// @brief Relation between the two systems and its parameters.
enum class TransformModel {
    SIMILARITY_3D,  ///< TX, TY, TZ, RX, RY, RZ, scale; each of them can be fixed to zero.
    CONGRUENT_2D,   ///< TX, TY, R: shapes and sizes do not change.
    SIMILARITY_2D,  ///< TX, TY, R, scale: shapes do not change.
    AFFINE_2D       ///< TX, TY, A11, A12, A21, A22: straight and parallel lines stay so.
};

/// @brief Number of coordinates of a point: 2 or 3.
[[nodiscard]] int dimensionOf(TransformModel model) noexcept;

/// @brief Names of the parameters in the order of HelmertEstimate::parameters.
[[nodiscard]] std::vector<std::string> parameterNames(TransformModel model);

/// @brief Point with Cartesian coordinates in both systems.
struct IdenticalPoint {
    std::string id;
    CoordVector source;            ///< [m]
    CoordVector target;            ///< [m]
    CoordMatrix sourceCovariance;  ///< [m^2], zero = exact coordinates.
    CoordMatrix targetCovariance;  ///< [m^2], zero = exact coordinates.
};

/// @brief What to estimate and how to test it.
struct HelmertSettings {
    TransformModel model{TransformModel::SIMILARITY_3D};
    /// Estimated parameters TX, TY, TZ, RX, RY, RZ, scale of SIMILARITY_3D, the others stay
    /// zero. The other models always estimate all their parameters.
    std::array<bool, 7> estimated{true, true, true, true, true, true, true};
    bool   knownAccuracy{true};      ///< False = the points have no accuracy, all weigh the same.
    bool   scaleBySigma0{true};      ///< Multiply the accuracy by the estimated sigma0.
    bool   removeOutliers{false};    ///< Leave out points that fail the test, one after another.
    double significance{0.001};      ///< Of the test of one point.
};

/// @brief target = translation + matrix * source.
struct LinearTransform {
    CoordVector translation;  ///< [m]
    CoordMatrix matrix;

    /// @brief Transformed point.
    [[nodiscard]] CoordVector apply(const CoordVector& source) const;
};

/**
 * @brief Similarity transformation with the matrix (1 + scale) * R.
 *
 * R = Rz(rz) * Ry(ry) * Rx(rx), a positive angle turns the point counter-clockwise when
 * looking against the axis (position vector convention). The coordinate frame convention
 * has the same matrix with all three angles of the opposite sign.
 *
 * @param translation [m]
 * @param rotation    About X, Y, Z [rad].
 * @param scale       Scale minus one.
 */
[[nodiscard]] LinearTransform similarity3d(const Eigen::Vector3d& translation,
                                           const Eigen::Vector3d& rotation, double scale);

/**
 * @brief Similarity transformation in a plane.
 * @param translation [m]
 * @param rotation    From the first axis towards the second one [rad].
 * @param scale       Scale minus one.
 */
[[nodiscard]] LinearTransform similarity2d(const Eigen::Vector2d& translation, double rotation,
                                           double scale);

/// @brief Fit of one identical point.
struct HelmertResidual {
    CoordVector residual;          ///< Target minus transformed source [m].
    CoordMatrix covariance;        ///< Of the residual [m^2].
    double      redundancy{0.0};   ///< Share of an error seen in the residual, 0 - 1.
    double      statistic{0.0};    ///< Squared weighted residual; NaN = cannot be tested.
    double      pValue{1.0};       ///< Of the test for a gross error; NaN = cannot be tested.
    bool        used{true};        ///< False = left out as an outlier.
    bool        suspicious{false}; ///< pValue below the significance level.
};

/// @brief Result of estimateHelmert().
struct HelmertEstimate {
    TransformModel  model{TransformModel::SIMILARITY_3D};
    LinearTransform transform;
    Eigen::VectorXd parameters;        ///< See parameterNames() [m, rad, 1]; scale minus one.
    Eigen::MatrixXd covariance;        ///< Of the parameters; zero for the fixed ones.
    CoordVector     centroid;          ///< Of the used source points [m].
    CoordVector     centroidShift;     ///< Transformed minus source there [m].
    CoordMatrix     centroidCovariance;///< Of centroidShift [m^2].
    double          sigma0{0.0};       ///< A posteriori; NaN without redundancy.
    double          varianceFactor{1.0};   ///< The covariances were multiplied by this.
    double          globalPValue{1.0}; ///< Test that sigma0 is 1; NaN if there is none.
    int             dof{0};
    int             iterations{0};
    /// The points fit much better after a reflection: the axes are swapped or have another
    /// direction in one of the files.
    bool            mirrored{false};
    std::vector<HelmertResidual> points;   ///< One for each identical point, same order.

    /**
     * @brief Covariance of a point transformed with the estimated parameters.
     * @param source           Point that was not used for the estimation.
     * @param sourceCovariance Its accuracy [m^2].
     */
    [[nodiscard]] CoordMatrix transformedCovariance(const CoordVector& source,
                                                    const CoordMatrix& sourceCovariance) const;

private:
    friend HelmertEstimate estimateHelmert(const std::vector<IdenticalPoint>&,
                                           const HelmertSettings&);
    /// Parameters with the shifts at the centroid: numerically safe for a small network.
    Eigen::MatrixXd m_reducedCovariance;
    CoordMatrix     m_basePoints;
};

/**
 * @brief Estimates a transformation from identical points.
 *
 * Least squares with errors in both systems (Gauss-Helmert model), iterated from a closed
 * solution, so rotations may be of any size.
 *
 * A point is tested for a gross error in all its coordinates: with sigma0 from the other
 * points (F test), or with the given accuracy (chi-square test) if scaleBySigma0 is false.
 *
 * @param points   Identical points; at least 3 not on one line for SIMILARITY_3D and AFFINE_2D,
 *                 2 for the other models.
 * @param settings Model, estimated parameters and tests.
 * @throws DataException            for too few points, or a point exact in both systems.
 * @throws SingularMatrixException  if the points do not determine the parameters.
 * @throws ConvergenceException     if the iterations do not converge.
 */
[[nodiscard]] HelmertEstimate estimateHelmert(const std::vector<IdenticalPoint>& points,
                                              const HelmertSettings&             settings);

} // namespace loki::geodesy
