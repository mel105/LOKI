#pragma once

#include <loki/geodesy/geodesyConfig.hpp>
#include <loki/geodesy/geodesyResult.hpp>
#include <loki/io/geodesyLoader.hpp>
#include <loki/math/ellipsoid.hpp>

#include <string>
#include <vector>

namespace loki::geodesy {

/**
 * @brief Geodetic problems on the ellipsoid or on a sphere, with accuracy.
 *
 * Task "inverse": length and azimuths of the lines between consecutive points.
 * Task "direct": end points from the start, azimuth and distance.
 * Task "line": geodesic and loxodrome between consecutive points, without accuracy.
 * Task "polygon": area and perimeter, compared with the area on a map.
 *
 * The accuracy is propagated by the Jacobians of geodesicAccuracy.hpp. The
 * errors of different points, and of the azimuth and the distance, are taken as
 * independent.
 */
class GeodesyAnalyzer {
public:

    /// @brief Sets the task, the reference body and the output directories.
    explicit GeodesyAnalyzer(const GeodesyAppConfig& cfg);

    /**
     * @brief Computes the task and writes the protocol and the CSV file.
     * @param loadResult  Data loaded by GeodesyLoader.
     * @throws DataException if there are too few points or an accuracy is not valid.
     */
    GeodesyResult run(const loki::io::GeodesyLoadResult& loadResult) const;

    /// @brief Computes the task, writes nothing.
    [[nodiscard]] GeodesyResult compute(const loki::io::GeodesyLoadResult& loadResult) const;

private:

    GeodesyAppConfig      m_cfg;
    loki::math::Ellipsoid m_ell;   ///< Ellipsoid of the coordinates.
    loki::math::Ellipsoid m_body;  ///< Ellipsoid or sphere the lines are on.

    std::vector<GeodesyPoint> _points(const loki::io::GeodesyLoadResult& data) const;
    GeodLineResult            _line(const GeodesyPoint& a, const GeodesyPoint& b,
                                    bool hasAccuracy) const;
    DirectPointResult         _end(const GeodesyPoint& start, const Eigen::VectorXd& measured,
                                   const Eigen::VectorXd& sigma) const;
    LineComparison            _comparison(const GeodesyPoint& a, const GeodesyPoint& b) const;
    PolygonComparison         _polygon(const std::vector<GeodesyPoint>& points,
                                       bool hasAccuracy) const;

    // geodesyReport.cpp
    void _writeProtocol(const GeodesyResult& result) const;
    void _writeCsv(const GeodesyResult& result, const std::string& dataset) const;
};

} // namespace loki::geodesy
