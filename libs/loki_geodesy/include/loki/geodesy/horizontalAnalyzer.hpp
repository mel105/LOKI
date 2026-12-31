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
     * @throws DataException, ConvergenceException, see adjustHorizontal().
     */
    HorizontalEstimate run(const HorizontalData& data) const;

    /// @brief Same as run() without writing files.
    [[nodiscard]] HorizontalEstimate estimate(const HorizontalData& data) const;

private:
    NetworkAppConfig m_cfg;

    void _writeProtocol(const HorizontalData& data, const HorizontalEstimate& e,
                        const std::string& dataset) const;
    void _writeCsv     (const HorizontalData& data, const HorizontalEstimate& e,
                        const std::string& dataset) const;
};

} // namespace loki::geodesy
