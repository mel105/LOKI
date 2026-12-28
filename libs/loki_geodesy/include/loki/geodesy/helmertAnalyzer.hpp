#pragma once

#include <loki/geodesy/coordTransform.hpp>
#include <loki/geodesy/helmertConfig.hpp>
#include <loki/geodesy/helmertEstimation.hpp>
#include <loki/io/geodesyLoader.hpp>
#include <loki/math/ellipsoid.hpp>

#include <Eigen/Dense>

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

namespace loki::geodesy {

/// @brief Point of the source file with the estimated transformation applied.
struct HelmertPoint {
    std::string                    id;
    Eigen::Vector3d                source;       ///< Cartesian [m].
    Eigen::Vector3d                transformed;  ///< Cartesian in the target system [m].
    std::optional<Eigen::Matrix3d> covariance;   ///< [m^2], only points not in the target file.
    std::optional<GeodPoint>       geodetic;     ///< Of transformed, only points on the Earth.
    std::optional<std::size_t>     residual;     ///< Index in HelmertEstimate::points.
};

/// @brief Result of HelmertAnalyzer::run().
struct HelmertResult {
    HelmertEstimate           estimate;
    std::vector<HelmertPoint> points;                ///< In the order of the source file.
    bool                      knownAccuracy{false};  ///< At least one file has the accuracy.
    bool                      onEarth{false};        ///< Geocentric coordinates near the surface.
    std::size_t               targetOnly{0};         ///< Points that only the target file has.
};

/**
 * @brief Program loki_helmert: transformation between two files with the same points.
 *
 * Points are paired by their names. Those that only the source file has are transformed
 * with the estimated parameters.
 */
class HelmertAnalyzer {
public:

    /// @brief Keeps the configuration; the output directories are used by run().
    explicit HelmertAnalyzer(const HelmertAppConfig& cfg);

    /**
     * @brief Estimates the parameters and writes the protocol and the CSV tables.
     * @param source Points in the first system, with names.
     * @param target Points in the second system, with names.
     * @throws DataException for repeated names or too few common points, see estimateHelmert().
     */
    HelmertResult run(const loki::io::GeodesyLoadResult& source,
                      const loki::io::GeodesyLoadResult& target) const;

    /// @brief Same as run() without writing files.
    [[nodiscard]] HelmertResult estimate(const loki::io::GeodesyLoadResult& source,
                                         const loki::io::GeodesyLoadResult& target) const;

private:
    HelmertAppConfig      m_cfg;
    loki::math::Ellipsoid m_targetEllipsoid;

    void _writeProtocol(const HelmertResult& result, const std::string& dataset) const;
    void _writeCsv     (const HelmertResult& result, const std::string& dataset) const;
};

} // namespace loki::geodesy
