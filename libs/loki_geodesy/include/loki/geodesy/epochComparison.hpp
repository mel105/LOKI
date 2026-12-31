#pragma once

#include <Eigen/Dense>

#include <cstddef>
#include <vector>

/**
 * @file epochComparison.hpp
 * @brief Movements of points between two epochs and the search for the points that moved.
 *
 * Coordinates are (E, N), or (Y, X) of S-JTSK. Rotations are clockwise, as bearings.
 */
namespace loki::geodesy {

/// @brief What the coordinate systems of the two epochs may differ in.
enum class EpochDatum {
    GIVEN,          ///< Nothing, both epochs are in one system.
    SHIFT,          ///< Two shifts.
    RIGID,          ///< Two shifts and a rotation, as two free networks with distances.
    SIMILARITY      ///< Two shifts, a rotation and a scale.
};

/// @brief Settings of compareEpochs().
struct EpochSettings {
    EpochDatum               datum{EpochDatum::GIVEN};
    std::vector<std::size_t> reference;          ///< Points that may be stable, empty = all.
    double                   significance{0.01}; ///< Of all tests.
    double                   power{0.8};         ///< Of finding the smallest detectable movement.
    /// Redundancy from which the accuracy was estimated (F tests), 0 = it is known (chi-square).
    int                      dof{0};
};

/// @brief Test of a hypothesis about several values together.
struct GroupTest {
    double statistic{0.0};      ///< Quadratic form with the given accuracy.
    int    dimension{0};
    double pValue{0.0};         ///< NaN without redundancy.
};

/// @brief Result for a point.
enum class PointStatus {
    STABLE,         ///< Did not move; holds the common system when that is estimated.
    UNCLEAR,        ///< Its movement is not larger than the errors of the measurements.
    MOVED,
    FIXED           ///< Known point of both networks without an accuracy, cannot be tested.
};

/// @brief Movement of a point from the first to the second epoch.
struct PointMovement {
    Eigen::Vector2d movement{Eigen::Vector2d::Zero()};      ///< [m]
    Eigen::Matrix2d covariance{Eigen::Matrix2d::Zero()};    ///< [m^2]
    double          pValue{0.0};        ///< Chance of such a movement of a stable point; NaN if fixed.
    double          detectable{0.0};    ///< Movement found in every direction with the given power [m].
    PointStatus     status{PointStatus::STABLE};
};

/// @brief Result of compareEpochs().
struct EpochComparison {
    std::vector<PointMovement> points;
    Eigen::MatrixXd            covariance;      ///< Of all movements [m^2], 2n x 2n.
    GroupTest                  congruence;      ///< No candidate moved.
    GroupTest                  stable;          ///< The same test of the stable points.
    /// False if no group of stable points was found; the system is then fitted to all candidates.
    bool                       stableFound{true};
    std::vector<std::size_t>   removed;         ///< Candidates that are not stable, the worst first.
    Eigen::Vector2d            centre{Eigen::Vector2d::Zero()};     ///< Of the transformation, epoch 1.
    /// System of epoch 2 minus system of epoch 1: shift of `centre` [m], rotation [rad], scale.
    Eigen::Vector4d            datum{Eigen::Vector4d::Zero()};
    Eigen::Vector4d            sigmaDatum{Eigen::Vector4d::Zero()};
};

/**
 * @brief Compares the coordinates of the same points in two independent epochs.
 *
 * With GIVEN every point is tested alone. Otherwise the systems are fitted to the candidates;
 * while the congruence test fails, the candidate that disturbs it most is left out. The
 * movements of all points are then relative to the stable ones, with the accuracy of the fit.
 * The covariances of free networks are singular and are accepted, if `datum` contains
 * everything that their measurements did not determine.
 *
 * @param first,second            Coordinates [m].
 * @param covariance1,covariance2 Of the coordinates [m^2], 2n x 2n in the order x1, y1, x2, ...
 * @throws DataException for wrong input or when the points do not determine the common system.
 */
[[nodiscard]] EpochComparison compareEpochs(const std::vector<Eigen::Vector2d>& first,
                                            const std::vector<Eigen::Vector2d>& second,
                                            const Eigen::MatrixXd&              covariance1,
                                            const Eigen::MatrixXd&              covariance2,
                                            const EpochSettings&                settings);

} // namespace loki::geodesy
