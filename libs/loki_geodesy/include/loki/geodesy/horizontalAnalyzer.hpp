#pragma once

#include <loki/geodesy/horizontalAdjustment.hpp>
#include <loki/geodesy/networkConfig.hpp>
#include <loki/geodesy/networkLoader.hpp>

#include <string>

namespace loki::geodesy {

/**
 * @brief Program loki_network for a horizontal network: adjustment, protocol and CSV tables.
 */
class HorizontalAnalyzer {
public:

    /// @brief Keeps the configuration; the output directories are used by run().
    explicit HorizontalAnalyzer(const NetworkAppConfig& cfg);

    /**
     * @brief Adjusts the network and writes the protocol and the CSV tables.
     *
     * With the task "plan" the values of the measurements are ignored and the tables have the
     * expected accuracy; the names of the files then have "_plan" after the dataset.
     *
     * @throws DataException, ConvergenceException, see adjustHorizontal().
     */
    HorizontalEstimate run(const HorizontalData& input) const;

    /// @brief Input with the values that planned measurements should have.
    [[nodiscard]] HorizontalData planned(HorizontalData data) const;

    /// @brief Same as run() without writing files; the input of a plan comes from planned().
    [[nodiscard]] HorizontalEstimate estimate(const HorizontalData& data) const;

private:
    NetworkAppConfig m_cfg;

    [[nodiscard]] HorizontalSettings _settings() const;
    void _writeProtocol(const HorizontalData& data, const HorizontalEstimate& e,
                        const std::string& dataset) const;
    void _writeCsv     (const HorizontalData& data, const HorizontalEstimate& e,
                        const std::string& dataset) const;
};

} // namespace loki::geodesy
