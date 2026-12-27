#pragma once

#include <filesystem>
#include <string>
#include <vector>
#include <map>

#include "loki/core/logger.hpp"
#include "loki/core/nanPolicy.hpp"

namespace loki {

// -----------------------------------------------------------------------------
//  TimeFormat
// -----------------------------------------------------------------------------

enum class TimeFormat {
    INDEX,
    GPS_TOTAL_SECONDS,
    GPS_WEEK_SOW,
    UTC,
    MJD,
    UNIX
};

// -----------------------------------------------------------------------------
//  InputMode
// -----------------------------------------------------------------------------

enum class InputMode {
    SINGLE_FILE,
    FILE_LIST,
    SCAN_DIRECTORY
};

// -----------------------------------------------------------------------------
//  MergeStrategy
// -----------------------------------------------------------------------------

enum class MergeStrategy {
    SEPARATE,
    MERGE
};

// -----------------------------------------------------------------------------
//  InputConfig
// -----------------------------------------------------------------------------

struct InputConfig {
    InputMode   mode{InputMode::SINGLE_FILE};

    std::filesystem::path file;
    std::vector<std::filesystem::path> files;
    std::filesystem::path scanDir;

    TimeFormat    timeFormat{TimeFormat::GPS_TOTAL_SECONDS};
    char          delimiter{';'};
    char          commentChar{'%'};

    std::vector<int> columns;
    std::vector<int> timeColumns;

    MergeStrategy mergeStrategy{MergeStrategy::SEPARATE};
};

// -----------------------------------------------------------------------------
//  OutputConfig
// -----------------------------------------------------------------------------

struct OutputConfig {
    LogLevel logLevel{LogLevel::INFO};
};


// -----------------------------------------------------------------------------
//  DeseasonalizationConfig
// -----------------------------------------------------------------------------

struct DeseasonalizationConfig {
    std::string strategy{"median_year"};
    int         maWindowSize{365};
    int         medianYearMinYears{5};
};


// -----------------------------------------------------------------------------
//  PlotOptionsConfig
// -----------------------------------------------------------------------------

/**
 * @brief Fine-grained options for individual plot types.
 */
struct PlotOptionsConfig {
    int acfMaxLag{0};
    int histogramBins{0};
};

// -----------------------------------------------------------------------------
//  PlotConfig
// -----------------------------------------------------------------------------

/**
 * @brief Configuration for plot output.
 */
struct PlotConfig {
    std::string outputFormat{"png"};
    std::string timeFormat{""};

    PlotOptionsConfig options{};

    bool timeSeries {true};
    bool comparison {false};
    bool histogram  {true};
    bool acf        {false};
    bool qqPlot     {false};
    bool boxplot    {false};
    bool pacfPlot                {true};   ///< PACF of residuals with confidence band.
};


// -----------------------------------------------------------------------------
//  StatsConfig
// -----------------------------------------------------------------------------

struct StatsConfig {
    bool      enabled   {true};
    NanPolicy nanPolicy {NanPolicy::SKIP};
    bool      hurst     {true};
};

// -----------------------------------------------------------------------------
//  SpatialInputConfig  (used by loki::io::SpatialLoader)
// -----------------------------------------------------------------------------

/**
 * @brief Input configuration for the loki_spatial loader.
 *
 * Replaces the generic InputConfig for spatial data files.
 *
 * commentPrefix: lines starting with this string are treated as comments.
 *   Accepted values: "#", "%", "!", "//", ";", "*"
 *
 * delimiter: single character separating columns.
 *   Use ' ' (space) to split on any whitespace sequence (most common).
 *
 * xColumn / yColumn: 0-based column indices for the X and Y coordinates.
 *
 * valueColumns: 0-based indices of columns to interpolate.
 *   Empty vector = all columns except xColumn and yColumn.
 *
 * noDataValue / noDataTolerance: observations with
 *   |value - noDataValue| <= noDataTolerance are skipped for that variable.
 *
 * coordinateUnit: informational only ("m", "km", "deg", "rad", "").
 *   No transformation is applied. For LLA in small regions, treat as
 *   Cartesian. For geodetic accuracy, project first with loki_geodesy.
 */
struct SpatialInputConfig {
    std::string          file             = "";
    char                 delimiter        = ' ';
    std::string          commentPrefix    = "#";
    int                  xColumn          = 0;
    int                  yColumn          = 1;
    std::vector<int>     valueColumns     = {};
    double               noDataValue      = -999.0;
    double               noDataTolerance  = 0.01;
    std::string          coordinateUnit   = "";
};

// -----------------------------------------------------------------------------
//  GeodesyInputConfig  (used by loki::io::GeodesyLoader)
// -----------------------------------------------------------------------------

struct GeodesyInputConfig {
    std::string file;                      ///< Input data file path (relative to INPUT/)
    std::string delimiter{ ";" };          ///< Column delimiter
    std::string coordSystem{ "ecef" };     ///< "ecef" | "geod" | "sphere" | "enu"
    int         stateSize{ 3 };            ///< 3 (position), 6 (with velocity) or 2 (plane)
    bool        hasCovarariance{ false };  ///< True if file contains covariance columns
    /// Meaning of the columns after the coordinates: "covariance" = upper triangle of the
    /// matrix, "sigma_correlation" = standard deviations, then correlations (12, 13, 23).
    std::string accuracyFormat{ "covariance" };
    /// Measured values between the coordinates and their covariance (e.g. azimuth and
    /// distance), then optionally as many standard deviations. Set by the program, not in JSON.
    int         measurementColumns{ 0 };
    /// The first column is the name of the point (any text). Set by the program, not in JSON.
    bool        pointNames{ false };
};

// -----------------------------------------------------------------------------
//  AppConfig
// -----------------------------------------------------------------------------

/**
 * @brief Configuration sections shared by every LOKI program.
 *
 * Each module derives its own XxxAppConfig from this struct and adds its
 * sections (see e.g. loki/qc/qcConfig.hpp). Module sections are parsed by
 * the module XxxConfigLoader, so a change of one module configuration
 * recompiles only that module.
 */
struct AppConfig {
    std::filesystem::path workspace;

    InputConfig         input;
    OutputConfig        output;
    PlotConfig          plots;
    StatsConfig         stats;

    std::filesystem::path logDir;
    std::filesystem::path csvDir;
    std::filesystem::path imgDir;
    std::filesystem::path protocolsDir;
};

} // namespace loki
