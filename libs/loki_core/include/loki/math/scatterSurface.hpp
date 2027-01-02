#pragma once

#include <Eigen/Dense>

#include <cstddef>
#include <vector>

namespace loki::math {

/// @brief Measured value at a place. Groups are for withoutGroups(), e.g. all values of one station.
struct SurfacePoint {
    double      x{0.0}, y{0.0};
    double      value{0.0};
    std::size_t group{0};
};

/// @brief How values at two places are related.
enum class SurfaceKernel {
    EXPONENTIAL,    ///< Covariance sill * exp(-r / range): kriging with an unknown trend.
    THIN_PLATE      ///< r^2 * ln(r): the smoothest surface, with noise a smoothing spline.
};

/// @brief Parameters of ScatterSurface. Variances have the unit of the value squared.
struct SurfaceModel {
    SurfaceKernel kernel    {SurfaceKernel::EXPONENTIAL};
    double        sill      {1.0};      ///< Variance of the surface; for THIN_PLATE the factor of the kernel, with r in the size of the area.
    double        range     {1.0};      ///< [unit of x, y], not used by THIN_PLATE.
    double        noise     {0.0};      ///< Variance of the error of one value.
    bool          slope     {false};    ///< Trend with a slope, otherwise an unknown constant; THIN_PLATE has always the slope.
};

/// @brief Estimate at a place.
struct SurfaceValue {
    double value   {0.0};
    double variance{0.0};               ///< Of the surface without the noise; NaN for THIN_PLATE.
};

/**
 * @brief Smooth surface through scattered values with errors.
 *
 * The classes of kriging and RBF in this library go exactly through the values
 * or know only one place left out. Here the values have errors, and the surface
 * without each group comes from one inversion instead of a new solution for
 * every group.
 */
class ScatterSurface {
public:
    /**
     * @brief Solves the system, O(n^3).
     * @throws DataException for too few points or wrong parameters.
     * @throws SingularMatrixException when the points do not define the surface, e.g. two same places without noise.
     */
    ScatterSurface(std::vector<SurfacePoint> points, const SurfaceModel& model);

    /// @brief Estimate at a place, O(n) for the value and O(n^2) for the variance.
    [[nodiscard]] SurfaceValue at(double x, double y) const;

    /// @brief Only the value, O(n).
    [[nodiscard]] double valueAt(double x, double y) const;

    /**
     * @brief Value at every point computed from the points of other groups.
     * @return In the order of the points; NaN where the others do not define the surface.
     */
    [[nodiscard]] std::vector<double> withoutGroups() const;

    [[nodiscard]] const std::vector<SurfacePoint>& points() const { return m_points; }

private:
    [[nodiscard]] double _kernel(double r) const;
    [[nodiscard]] Eigen::VectorXd _row(double x, double y) const;

    std::vector<SurfacePoint> m_points;
    SurfaceModel              m_model;
    Eigen::Index              m_terms{1};       ///< Of the trend.
    double                    m_x0{0.0}, m_y0{0.0}, m_scale{1.0};
    Eigen::MatrixXd           m_inverse;
    Eigen::VectorXd           m_weights;        ///< Inverse times the values.
};

} // namespace loki::math
