#pragma once

#include <loki/geodesy/deformationConfig.hpp>

#include <Eigen/Dense>

#include <filesystem>
#include <string>
#include <vector>

namespace loki::geodesy {

/// @brief Points measured in both epochs, metres.
struct DeformationData {
    std::vector<std::string>     ids;
    std::vector<Eigen::Vector2d> first;
    std::vector<Eigen::Vector2d> second;
    Eigen::MatrixXd              covariance1;       ///< [m^2], 2n x 2n
    Eigen::MatrixXd              covariance2;
    std::vector<std::string>     onlyFirst;         ///< Points missing in the second epoch.
    std::vector<std::string>     onlySecond;
    bool                         freeNetwork{false};    ///< An epoch is a free network.
    /// Redundancy of both networks when their accuracy was estimated from the fit, else 0.
    int                          dof{0};
    std::string                  dataset;           ///< Name for the output files.
};

/**
 * @brief Reads the coordinates of both epochs.
 *
 * A file is a table
 *   name; two coordinates [m]; their sigmas [mm]; correlation (0 if it is missing)
 * or the result network_*_positions.csv of loki_network; the file network_*_covariance.csv
 * next to it then gives the correlations of all points. A file that is not in INPUT/ is
 * looked for among the CSV results of the workspace.
 *
 * @throws FileNotFoundException, ParseException with the number of the line, DataException.
 */
[[nodiscard]] DeformationData loadEpochs(const DeformationAppConfig& cfg);

} // namespace loki::geodesy
