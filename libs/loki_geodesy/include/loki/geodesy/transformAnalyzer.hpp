#pragma once

#include <loki/geodesy/coordConverter.hpp>
#include <loki/geodesy/propagationCheck.hpp>
#include <loki/geodesy/transformConfig.hpp>
#include <loki/io/geodesyLoader.hpp>
#include <loki/math/ellipsoid.hpp>
#include <loki/math/errorEllipse.hpp>

#include <Eigen/Dense>
#include <optional>
#include <string>
#include <vector>

namespace loki::geodesy {

/// @brief Horizontal error ellipse at the chosen confidence level.
struct PlanEllipse {
    double a         {0.0};  ///< Semi-major axis [m].
    double b         {0.0};  ///< Semi-minor axis [m].
    double azimuthDeg{0.0};  ///< Major axis, clockwise from north, [0, 180).
};

/// @brief Distortion of the map at a point, see ProjectionDistortion.
struct PointDistortion {
    ProjectionDistortion projection;
    double               heightFactor{1.0};  ///< Length on the ellipsoid / length at height h.
};

/// @brief One converted point. The covariances are empty when the file has no accuracy.
struct TransformedPoint {
    Eigen::VectorXd                 inputPosition;
    Eigen::MatrixXd                 inputCovariance;     ///< Units of the input position.
    Eigen::VectorXd                 outputPosition;
    Eigen::MatrixXd                 outputCovariance;    ///< Units of the output position.
    Eigen::MatrixXd                 outputCovarianceM;   ///< In metres, see metresPerUnit().
    std::optional<PlanEllipse>      ellipse;             ///< Not for ECEF: it has no plan view.
    std::optional<PropagationCheck> check;               ///< Only the simulated points.
    std::optional<Eigen::Vector3d>  frameShift;          ///< East, north, up [m] between frames.
    std::optional<PointDistortion>  distortion;          ///< Only when the output is a map.
};

/// @brief Result of TransformAnalyzer::run().
struct TransformResult {
    std::vector<TransformedPoint> points;
    bool                          hasAccuracy{false};
    int                           checksFailed{0};
};

/**
 * @brief Fills an automatic UTM zone (0) with the zone and hemisphere of the first point.
 *
 * All points of a file get the same zone, otherwise their coordinates could not
 * be compared. Call it before the constructor of TransformAnalyzer.
 */
void resolveUtmZone(TransformConfig& cfg, const loki::io::GeodesyLoadResult& points);

/**
 * @brief Converts points between coordinate systems together with their accuracy.
 *
 * Without accuracy columns only the coordinates are converted. With them the
 * covariance is propagated with the Jacobian, error ellipses are computed and
 * the first points are checked by a Monte Carlo simulation.
 */
class TransformAnalyzer {
public:

    /**
     * @brief Sets up the conversion.
     * @param cfg Complete configuration; the output directories are used by run().
     * @throws ConfigException for an unknown system, a wrong projection or an open UTM zone.
     */
    explicit TransformAnalyzer(const TransformAppConfig& cfg);

    /**
     * @brief Converts all points and writes the protocol and the CSV tables.
     * @param points Points read by loki::io::GeodesyLoader.
     * @throws DataException if a covariance matrix is not valid.
     */
    TransformResult run(const loki::io::GeodesyLoadResult& points) const;

    /// @brief Converts all points without writing files.
    [[nodiscard]] TransformResult convert(const loki::io::GeodesyLoadResult& points) const;

private:
    TransformAppConfig    m_cfg;
    loki::math::Ellipsoid m_ell;
    CoordConverter        m_converter;

    /// Covariance of the file converted to the units of the position.
    Eigen::MatrixXd _toPositionUnits(const Eigen::MatrixXd& covariance,
                                     const Eigen::VectorXd& position) const;
    PointDistortion _distortion(const Eigen::VectorXd& mapPosition) const;
    PlanEllipse     _planEllipse(const Eigen::MatrixXd& covarianceM) const;
    bool            _passed(const PropagationCheck& check) const noexcept;

    void _writeProtocol(const TransformResult& result, const std::string& dataset) const;
    void _writeCsv     (const TransformResult& result, const std::string& dataset) const;
};

} // namespace loki::geodesy
