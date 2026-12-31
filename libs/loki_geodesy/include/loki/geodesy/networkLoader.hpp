#pragma once

#include <loki/geodesy/horizontalAdjustment.hpp>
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

/// @brief Input of a levelling network.
struct NetworkData {
    std::vector<NetworkPointRow>       points;
    std::vector<NetworkObservationRow> observations;
    std::filesystem::path              observationsPath;
};

/**
 * @brief Reads both input files of a levelling network.
 *
 * Empty lines and lines with # are skipped. Cells of the points may be empty.
 *
 * @throws FileNotFoundException, ParseException with the number of the line.
 */
[[nodiscard]] NetworkData loadNetwork(const NetworkAppConfig& cfg);

/// @brief Input of a horizontal network in metres and radians.
struct HorizontalData {
    std::vector<PlanPoint>       points;        ///< Points with measurements.
    std::vector<PlanObservation> observations;
    std::vector<std::string>     sets;          ///< Name of every set of directions.
    std::vector<std::string>     unused;        ///< Points without measurements.
    std::filesystem::path        observationsPath;
};

/**
 * @brief Reads both input files of a horizontal network.
 *
 * Points: name; role ("fixed", "weighted", "new"); two coordinates [m]; their sigmas [mm] and
 * correlation for "weighted". Points that only the measurements have are new.
 *
 * Measurements, the first cell is the type; the last ones (accuracy) may be missing:
 *   distance;  from; to; value [m]; sigma [mm]
 *   direction; station; target; value; sigma; name of the set
 *   angle;     station; left target; right target; value; sigma
 *   bearing;   from; to; value; sigma
 *   vector;    from; to; two differences [m]; two sigmas [mm]; correlation
 *
 * @throws FileNotFoundException, ParseException with the number of the line, DataException.
 */
[[nodiscard]] HorizontalData loadHorizontalNetwork(const NetworkAppConfig& cfg);

} // namespace loki::geodesy
