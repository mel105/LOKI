#pragma once

#include <loki/geodesy/crustLoadLoader.hpp>
#include <loki/geodesy/deformationConfig.hpp>
#include <loki/geodesy/loadGreen.hpp>

#include <Eigen/Dense>

#include <vector>

namespace loki::geodesy {

/// @brief Movement of the surface under and around the loads.
struct CrustLoadResult {
    std::vector<double>          areas;             ///< Of the loads [m^2].
    double                       mass{0.0};         ///< Of all loads together [kg].
    std::vector<Eigen::Vector3d> movements;         ///< Of the points: two axes of the file, up [m].
    std::vector<Eigen::Vector2d> map;               ///< Nodes, row by row.
    std::vector<Eigen::Vector3d> mapMovements;      ///< [m]
    std::vector<double>          distances;         ///< From a point load [m].
    std::vector<LoadResponse>    responses;         ///< To a point load of 1 kg [m].
};

/**
 * @brief Program loki_deformation, task "load": movement of the Earth surface by a load.
 */
class CrustLoadAnalyzer {
public:

    /// @brief Keeps the configuration; the output directories are used by run().
    explicit CrustLoadAnalyzer(const DeformationAppConfig& cfg);

    /**
     * @brief Computes the movements and writes the protocol and the CSV tables.
     * @throws DataException for a load over 5000 km large; AlgorithmException, see loadLoveTable().
     */
    CrustLoadResult run(const CrustLoadData& data) const;

    /// @brief Same as run() without writing files.
    [[nodiscard]] CrustLoadResult estimate(const CrustLoadData& data) const;

private:
    DeformationAppConfig m_cfg;

    void _writeProtocol(const CrustLoadData& data, const CrustLoadResult& r) const;
    void _writeCsv     (const CrustLoadData& data, const CrustLoadResult& r) const;
};

} // namespace loki::geodesy
