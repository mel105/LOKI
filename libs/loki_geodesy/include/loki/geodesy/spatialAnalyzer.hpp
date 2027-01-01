#pragma once

#include <loki/geodesy/networkConfig.hpp>
#include <loki/geodesy/networkLoader.hpp>
#include <loki/geodesy/spatialAdjustment.hpp>

#include <string>

namespace loki::geodesy {

/**
 * @brief Program loki_network for a network in space: adjustment, protocol and CSV tables.
 */
class SpatialAnalyzer {
public:

    /// @brief Keeps the configuration; the output directories are used by run().
    explicit SpatialAnalyzer(const NetworkAppConfig& cfg);

    /**
     * @brief Adjusts the network and writes the protocol and the CSV tables.
     *
     * With the task "plan" the values of the measurements are ignored and the tables have the
     * expected accuracy; the names of the files then have "_plan" after the dataset.
     *
     * @throws DataException, ConvergenceException, see adjustSpatial().
     */
    SpatialEstimate run(const SpatialData& input) const;

    /// @brief Input with the values that planned measurements should have.
    [[nodiscard]] SpatialData planned(SpatialData data) const;

    /// @brief Same as run() without writing files; the input of a plan comes from planned().
    [[nodiscard]] SpatialEstimate estimate(const SpatialData& data) const;

private:
    NetworkAppConfig m_cfg;

    [[nodiscard]] SpatialSettings _settings(const SpatialData& data) const;
    void _writeProtocol(const SpatialData& data, const SpatialEstimate& e,
                        const std::string& dataset) const;
    void _writeCsv     (const SpatialData& data, const SpatialEstimate& e,
                        const std::string& dataset) const;
};

} // namespace loki::geodesy
