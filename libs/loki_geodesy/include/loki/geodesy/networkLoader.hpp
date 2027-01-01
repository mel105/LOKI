#pragma once

#include <loki/geodesy/horizontalAdjustment.hpp>
#include <loki/geodesy/networkConfig.hpp>
#include <loki/geodesy/spatialAdjustment.hpp>
#include <loki/geodesy/spatialFrame.hpp>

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
 * The task "plan" ignores the measured values, they may be empty; every point needs coordinates.
 *
 * @throws FileNotFoundException, ParseException with the number of the line, DataException.
 */
[[nodiscard]] HorizontalData loadHorizontalNetwork(const NetworkAppConfig& cfg);

/// @brief Input of a network in space in metres and radians.
struct SpatialData {
    std::vector<SpatialPoint>       points;        ///< Points with measurements.
    std::vector<SpatialObservation> observations;
    std::vector<std::string>        sets;          ///< Name of every set of directions.
    std::vector<std::string>        unused;        ///< Points without measurements.
    std::filesystem::path           observationsPath;
    SpatialFrame                    frame;         ///< System of the coordinates in the files.
};

/**
 * @brief Reads both input files of a network in space.
 *
 * Points: name; role ("fixed", "weighted", "new"); three coordinates; their sigmas to the east,
 * north and up [mm] for "weighted"; deflection of the vertical xi; eta [arcsec]; height of the
 * geoid [m]. Everything after the role may be missing for a new point.
 *
 * Measurements, the first cell is the type; sigma and the cells after it may be missing:
 *   distance;  from; to; value [m]; sigma [mm]; height of the instrument; of the target [m]
 *   zenith;    from; to; value; sigma; height of the instrument; of the target [m]
 *   direction; station; target; value; sigma; name of the set
 *   angle;     station; left target; right target; value; sigma
 *   azimuth;   from; to; value; sigma
 *   height;    from; to; levelled height difference [m]; sigma [mm]
 *   vector;    from; to; three differences [m]; three sigmas [mm]; correlations 12; 13; 23
 *
 * Vectors are geocentric (dX, dY, dZ); with the coordinates "local" they are dE, dN, dU.
 * The task "plan" ignores the measured values, they may be empty; every point needs coordinates.
 *
 * @throws FileNotFoundException, ParseException with the number of the line, DataException.
 */
[[nodiscard]] SpatialData loadSpatialNetwork(const NetworkAppConfig& cfg);

} // namespace loki::geodesy
