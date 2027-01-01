#include <loki/geodesy/crustLoadAnalyzer.hpp>

#include "areaTable.hpp"

#include <loki/core/exceptions.hpp>
#include <loki/core/logger.hpp>
#include <loki/geodesy/geodesicLine.hpp>
#include <loki/geodesy/geodesicPolygon.hpp>

#include <algorithm>
#include <cmath>
#include <numbers>

using namespace loki;

namespace loki::geodesy {

namespace {

constexpr double TO_RAD       = std::numbers::pi / 180.0;
constexpr double MAX_EXTENT   = 5.0e6;      // of a load [m]
constexpr double MAX_SIDE     = 25.0e3;     // longer geodesics are curved in the plane of a point [m]
constexpr double CURVE_START  = 1.0;        // of the curve of a point load [m]
constexpr double CURVE_END    = 2.0e7;      // [m]
constexpr int    CURVE_STEPS  = 146;        // 20 in a decade

const math::Ellipsoid& ellipsoid()
{
    static const math::Ellipsoid ELL = math::makeEllipsoid("WGS84");
    return ELL;
}

/// Load with the sides divided along geodesics.
std::vector<Eigen::Vector2d> densify(const std::vector<Eigen::Vector2d>& vertices)
{
    std::vector<Eigen::Vector2d> out;
    for (std::size_t i = 0; i < vertices.size(); ++i) {
        const Eigen::Vector2d& a = vertices[i];
        const Eigen::Vector2d& b = vertices[(i + 1) % vertices.size()];
        out.push_back(a);
        const GeodesicResult side  = geodesicInverse(a.y(), a.x(), b.y(), b.x(), ellipsoid());
        const int            count = static_cast<int>(std::ceil(side.distance / MAX_SIDE));
        for (int k = 1; k < count; ++k) {
            const DirectResult p = geodesicDirect(a.y(), a.x(), side.azimuthFwd,
                                                  side.distance * k / count, ellipsoid());
            out.emplace_back(p.lon2, p.lat2);
        }
    }
    return out;
}

/// Vertices as seen from a point: east, north with true distances [m].
std::vector<Eigen::Vector2d> relative(const std::vector<Eigen::Vector2d>& vertices,
                                      const Eigen::Vector2d& point, bool geodetic)
{
    std::vector<Eigen::Vector2d> out;
    out.reserve(vertices.size());
    for (const Eigen::Vector2d& v : vertices) {
        if (!geodetic) {
            out.push_back(v - point);
            continue;
        }
        const GeodesicResult g = geodesicInverse(point.y(), point.x(), v.y(), v.x(), ellipsoid());
        out.emplace_back(g.distance * std::sin(g.azimuthFwd * TO_RAD),
                         g.distance * std::cos(g.azimuthFwd * TO_RAD));
    }
    return out;
}

} // namespace

CrustLoadAnalyzer::CrustLoadAnalyzer(const DeformationAppConfig& cfg) : m_cfg(cfg) {}

CrustLoadResult CrustLoadAnalyzer::estimate(const CrustLoadData& data) const
{
    if (data.loads.empty()) throw DataException("CrustLoadAnalyzer: no loads.");
    CrustLoadResult                           r;
    std::vector<std::vector<Eigen::Vector2d>> outlines, areas;
    for (const LoadPolygon& load : data.loads) {
        areas.push_back(load.vertices);
        for (const Eigen::Vector2d& v : relative(load.vertices, load.vertices.at(0), data.geodetic)) {
            if (v.norm() > MAX_EXTENT) {
                throw DataException("The load '" + load.name + "' is over 5000 km large. "
                                    "Check the coordinates, or divide it.");
            }
        }
        if (data.geodetic) {
            std::vector<GeodPoint> vertices;
            for (const Eigen::Vector2d& v : load.vertices) vertices.push_back({v.y(), v.x(), 0.0});
            r.areas.push_back(geodesicPolygon(vertices, ellipsoid()).area);
            outlines.push_back(densify(load.vertices));
        } else {
            r.areas.push_back(planeArea(load.vertices));
            outlines.push_back(load.vertices);
        }
        r.mass += r.areas.back() * load.surfaceMass;
    }

    const LoadGreen green(loadLoveTable(data.earth));
    const auto      movement = [&](const Eigen::Vector2d& point) {
        Eigen::Vector3d sum = Eigen::Vector3d::Zero();
        for (std::size_t i = 0; i < outlines.size(); ++i) {
            sum += loadMovement(relative(outlines[i], point, data.geodetic),
                                data.loads[i].surfaceMass, green);
        }
        return sum;
    };
    for (const Eigen::Vector2d& p : data.points) r.movements.push_back(movement(p));
    r.map = mapNodes(areas, data.geodetic, m_cfg.deformation.load.mapPoints,
                     m_cfg.deformation.load.mapMargin);
    for (const Eigen::Vector2d& p : r.map) r.mapMovements.push_back(movement(p));
    for (int i = 0; i <= CURVE_STEPS; ++i) {
        r.distances.push_back(CURVE_START * std::pow(CURVE_END / CURVE_START,
                                                     static_cast<double>(i) / CURVE_STEPS));
        r.responses.push_back(green.point(r.distances.back() / green.radius()));
    }
    return r;
}

CrustLoadResult CrustLoadAnalyzer::run(const CrustLoadData& data) const
{
    CrustLoadResult r = estimate(data);
    LOKI_INFO("CrustLoadAnalyzer: " + std::to_string(r.movements.size()) + " points, map with "
              + std::to_string(r.map.size()) + " nodes");
    _writeProtocol(data, r);
    _writeCsv(data, r);
    return r;
}

} // namespace loki::geodesy
