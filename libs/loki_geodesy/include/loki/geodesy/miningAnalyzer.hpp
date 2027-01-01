#pragma once

#include <loki/geodesy/deformationConfig.hpp>
#include <loki/geodesy/miningLoader.hpp>
#include <loki/geodesy/miningSubsidence.hpp>

#include <Eigen/Dense>

#include <vector>

namespace loki::geodesy {

/// @brief Principal strains, or curvatures, and the direction of the larger one.
struct PrincipalValues {
    double          largest{0.0};
    double          smallest{0.0};
    Eigen::Vector2d direction{Eigen::Vector2d::UnitX()};
};

/// @brief Principal values of a symmetric tensor in a plane.
[[nodiscard]] PrincipalValues principalValues(const Eigen::Matrix2d& tensor);

/// @brief Deformation of the surface over the panels.
struct MiningResult {
    std::vector<double>                   radii;    ///< Of main influences, by panels [m].
    std::vector<Eigen::Vector2d>          map;      ///< Nodes, row by row.
    std::vector<std::vector<GroundState>> maps;     ///< By dates; the last one is the final state.
    std::vector<GroundState>              points;   ///< Final state of the points.
    std::vector<double>                   times;    ///< Of the development [year], empty without times.
    std::vector<std::vector<GroundState>> history;  ///< By points and times.
};

/**
 * @brief Program loki_deformation, task "mining": subsidence over mined panels.
 */
class MiningAnalyzer {
public:

    /// @brief Keeps the configuration; the output directories are used by run().
    explicit MiningAnalyzer(const DeformationAppConfig& cfg);

    /**
     * @brief Computes the deformation and writes the protocol and the CSV tables.
     * @throws DataException, see minedStrips().
     */
    MiningResult run(const MiningData& data) const;

    /// @brief Same as run() without writing files.
    [[nodiscard]] MiningResult estimate(const MiningData& data) const;

private:
    DeformationAppConfig m_cfg;

    void _writeProtocol(const MiningData& data, const MiningResult& r) const;
    void _writeCsv     (const MiningData& data, const MiningResult& r) const;
};

} // namespace loki::geodesy
