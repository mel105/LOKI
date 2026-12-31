#pragma once

#include <loki/geodesy/networkConfig.hpp>

#include <Eigen/Dense>

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace loki::geodesy {

/// @brief Line of the file with the points.
struct NetworkPointRow {
    std::string                    id;
    std::optional<double>          height;      ///< Known height [m].
    double                         sigmaMm{0.0};
    std::optional<Eigen::Vector2d> plan;        ///< Coordinates for the map [m].
};

/// @brief Line of the file with the measured height differences.
struct NetworkObservationRow {
    std::string from;
    std::string to;
    double      difference;     ///< Height of `to` minus height of `from` [m].
    double      weight;         ///< Length [km], number of setups or sigma [mm].
};

/// @brief Input of loki_network.
struct NetworkData {
    std::vector<NetworkPointRow>       points;
    std::vector<NetworkObservationRow> observations;
    std::filesystem::path              observationsPath;
};

/**
 * @brief Reads both input files of loki_network.
 *
 * Empty lines and lines with # are skipped. Cells of the points may be empty.
 *
 * @throws FileNotFoundException, ParseException with the number of the line.
 */
[[nodiscard]] NetworkData loadNetwork(const NetworkAppConfig& cfg);

} // namespace loki::geodesy
