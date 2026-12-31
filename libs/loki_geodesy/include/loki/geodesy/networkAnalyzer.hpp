#pragma once

#include <loki/geodesy/levellingAdjustment.hpp>
#include <loki/geodesy/networkConfig.hpp>
#include <loki/geodesy/networkLoader.hpp>

#include <Eigen/Dense>

#include <optional>
#include <string>
#include <vector>

namespace loki::geodesy {

/// @brief Result of NetworkAnalyzer::run().
struct NetworkResult {
    std::vector<LevellingPoint>                 points;        ///< Points with measurements.
    std::vector<std::optional<Eigen::Vector2d>> plan;          ///< Of the same points [m].
    std::vector<LevellingObservation>           observations;
    std::vector<double>                         weightColumn;  ///< As in the file.
    std::vector<LevellingClosure>               closures;      ///< Of all measurements.
    LevellingEstimate                           estimate;
    std::vector<std::string>                    unused;        ///< Points without measurements.
    /// Accuracy of 1 km or one setup from the loops without outliers [mm]; with weights "sigma"
    /// the ratio to the given accuracy. NaN without loops.
    double                                      loopSigma{0.0};
};

/**
 * @brief Program loki_network: adjustment of a levelling network.
 */
class NetworkAnalyzer {
public:

    /// @brief Keeps the configuration; the output directories are used by run().
    explicit NetworkAnalyzer(const NetworkAppConfig& cfg);

    /**
     * @brief Adjusts the network and writes the protocol and the CSV tables.
     * @throws DataException for repeated points or a network that cannot be computed.
     */
    NetworkResult run(const NetworkData& data) const;

    /// @brief Same as run() without writing files.
    [[nodiscard]] NetworkResult estimate(const NetworkData& data) const;

private:
    NetworkAppConfig m_cfg;

    void _writeProtocol(const NetworkResult& result, const std::string& dataset) const;
    void _writeCsv     (const NetworkResult& result, const std::string& dataset) const;
};

} // namespace loki::geodesy
