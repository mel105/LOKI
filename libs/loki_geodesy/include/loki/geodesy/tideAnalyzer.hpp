#pragma once

#include <loki/geodesy/deformationConfig.hpp>
#include <loki/geodesy/skyTime.hpp>
#include <loki/geodesy/solidTide.hpp>
#include <loki/geodesy/tideLoader.hpp>
#include <loki/geodesy/timeZone.hpp>

#include <Eigen/Dense>

#include <vector>

namespace loki::geodesy {

/// @brief Movement of one point in time, all vectors are east, north, up [m].
struct TideSeries {
    Eigen::Vector3d              permanent{Eigen::Vector3d::Zero()};    ///< Part that never changes.
    std::vector<SolidTideParts>  solid;
    std::vector<Eigen::Vector3d> ocean;     ///< Zeros without the file of the ocean loading.
    std::vector<Eigen::Vector3d> total;     ///< Without the permanent part, if it is removed.
};

/// @brief Solid Earth tide of the whole Earth at one instant.
struct TideGlobe {
    SkyTime                      time;      ///< When the first point is the highest.
    std::vector<Eigen::Vector2d> places;    ///< Latitude, longitude [deg], row by row.
    std::vector<double>          up;        ///< [m]
    Eigen::Vector2d              moon;      ///< Latitude, longitude of the place under the Moon [deg].
    Eigen::Vector2d              sun;
};

/// @brief Results of the task "tide".
struct TideResult {
    std::vector<SkyTime>    times;
    std::vector<TideSeries> series;         ///< By points.
    TideGlobe               globe;
};

/**
 * @brief Program loki_deformation, task "tide": movement of points by the Moon and the Sun.
 */
class TideAnalyzer {
public:

    /// @brief Keeps the configuration; the output directories are used by run().
    explicit TideAnalyzer(const DeformationAppConfig& cfg);

    /**
     * @brief Computes the movement and writes the protocol and the CSV tables.
     * @throws DataException for too many values; ParseException for a wrong start.
     */
    TideResult run(const TideData& data) const;

    /// @brief Same as run() without writing files.
    [[nodiscard]] TideResult estimate(const TideData& data) const;

private:
    DeformationAppConfig m_cfg;
    TimeZone             m_zone;

    void _writeProtocol(const TideData& data, const TideResult& r) const;
    void _writeCsv     (const TideData& data, const TideResult& r) const;
};

} // namespace loki::geodesy
