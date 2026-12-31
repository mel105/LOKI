#pragma once

#include <loki/geodesy/deformationConfig.hpp>
#include <loki/geodesy/deformationLoader.hpp>
#include <loki/geodesy/epochComparison.hpp>
#include <loki/geodesy/strain.hpp>

#include <optional>
#include <vector>

namespace loki::geodesy {

/// @brief Everything loki_deformation computes.
struct DeformationResult {
    EpochComparison               epochs;
    std::optional<StrainEstimate> strain;       ///< Of the whole area; empty if it cannot be computed.
    std::vector<TriangleStrain>   triangles;
    int                           dof{0};       ///< Used by the tests, 0 = known accuracy.
};

/**
 * @brief Program loki_deformation: movements of points between two epochs and the strain.
 */
class DeformationAnalyzer {
public:

    /// @brief Keeps the configuration; the output directories are used by run().
    explicit DeformationAnalyzer(const DeformationAppConfig& cfg);

    /**
     * @brief Compares the epochs and writes the protocol and the CSV tables.
     * @throws DataException, see compareEpochs().
     */
    DeformationResult run(const DeformationData& data) const;

    /// @brief Same as run() without writing files.
    [[nodiscard]] DeformationResult estimate(const DeformationData& data) const;

private:
    DeformationAppConfig m_cfg;

    void _writeProtocol(const DeformationData& data, const DeformationResult& r) const;
    void _writeCsv     (const DeformationData& data, const DeformationResult& r) const;
};

} // namespace loki::geodesy
