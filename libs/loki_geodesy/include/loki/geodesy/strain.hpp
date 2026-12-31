#pragma once

#include <Eigen/Dense>

#include <array>
#include <cstddef>
#include <vector>

/**
 * @file strain.hpp
 * @brief Strain tensor of an area from the movements of its points.
 *
 * Axes and bearings as in epochComparison.hpp. Extension is positive, rotation is clockwise.
 * Valid for small deformations: the error is about half of the square of the rotation.
 */
namespace loki::geodesy {

/// @brief Value with its standard deviation.
struct StrainValue {
    double value{0.0};
    double sigma{0.0};
};

/// @brief Homogeneous strain of an area or of a triangle; without units (1e-6 = 1 mm per km).
struct StrainEstimate {
    Eigen::Vector2d centre{Eigen::Vector2d::Zero()};            ///< Of the points [m].
    Eigen::Vector3d tensor{Eigen::Vector3d::Zero()};            ///< e11, e22, e12.
    Eigen::Matrix3d covariance{Eigen::Matrix3d::Zero()};
    StrainValue     rotation;           ///< [rad], relative to the system of the movements.
    StrainValue     largest;            ///< Principal strain, the largest extension.
    StrainValue     smallest;           ///< Principal strain, the smallest extension.
    StrainValue     bearing;            ///< Of `largest` in [0, pi) [rad], sigma NaN = unknown.
    StrainValue     dilatation;         ///< Relative change of the area.
    StrainValue     shear;              ///< Largest engineering shear, largest - smallest.
    double          pValue{0.0};        ///< Chance of such a strain without a deformation.
    int             dof{0};
    double          sigma0{0.0};        ///< Fit of the points to one strain, NaN if dof is 0.
    double          homogeneityPValue{0.0};     ///< NaN if dof is 0.
    /// The covariance was multiplied by sigma0^2, because one strain does not fit the points.
    bool            scaled{false};
};

/// @brief Strain of one triangle.
struct TriangleStrain {
    std::array<std::size_t, 3> points{};
    StrainEstimate             strain;
};

/**
 * @brief Strain that fits the movements of a group of points best (weighted least squares).
 *
 * @param positions    Of all points [m].
 * @param movements    Of all points [m].
 * @param covariance   Of all movements [m^2], 2n x 2n; may miss shifts, a rotation and a scale.
 * @param group        At least 3 points that are not on a line.
 * @param significance When the test of homogeneity fails, the accuracy is multiplied by sigma0.
 * @param dof          Redundancy from which the accuracy was estimated, 0 = it is known.
 * @throws DataException if the group does not determine the strain.
 */
[[nodiscard]] StrainEstimate estimateStrain(const std::vector<Eigen::Vector2d>& positions,
                                            const std::vector<Eigen::Vector2d>& movements,
                                            const Eigen::MatrixXd&              covariance,
                                            const std::vector<std::size_t>&     group,
                                            double significance, int dof);

/**
 * @brief Strain of every triangle of the Delaunay triangulation of the points.
 * @param minAngleRad Triangles with a smaller angle are left out, they are too narrow.
 * @see estimateStrain(); triangles whose three points have no accuracy are left out too.
 */
[[nodiscard]] std::vector<TriangleStrain>
triangleStrains(const std::vector<Eigen::Vector2d>& positions,
                const std::vector<Eigen::Vector2d>& movements, const Eigen::MatrixXd& covariance,
                double minAngleRad, int dof);

} // namespace loki::geodesy
