#include <loki/geodesy/spatialFrame.hpp>

#include <loki/core/exceptions.hpp>
#include <loki/math/ellipsoid.hpp>

#include <cstdlib>

using namespace loki;

namespace loki::geodesy {

namespace {

constexpr double LOCAL_LATITUDE  = 45.0;
constexpr double LOCAL_LONGITUDE = 0.0;

/// Local coordinates in the order east, north.
Eigen::Vector3d turned(const Eigen::Vector3d& p, bool south)
{
    return south ? Eigen::Vector3d(-p.x(), -p.y(), p.z()) : p;
}

Eigen::Vector3d middle(const std::vector<Eigen::Vector3d>& points, bool south)
{
    if (points.empty()) throw DataException("No point of the network has coordinates.");
    Eigen::Vector3d sum = Eigen::Vector3d::Zero();
    for (const Eigen::Vector3d& p : points) sum += turned(p, south) / static_cast<double>(points.size());
    return sum;
}

InputCoordSystem systemOf(const SpatialNetworkConfig& c)
{
    return c.coordinates == "local" ? InputCoordSystem::UTM : inputCoordSystemFromString(c.coordinates);
}

SystemDefinition definitionOf(const NetworkConfig& cfg, const std::vector<Eigen::Vector3d>& given)
{
    const SpatialNetworkConfig&  c     = cfg.spatial;
    const bool                   south = cfg.planeAxes == "yx";
    const loki::math::Ellipsoid  ell   = loki::math::makeEllipsoid("GRS80");
    SystemDefinition             d;
    if (c.coordinates == "local") {
        const Eigen::Vector3d origin = middle(given, south);
        ProjectionParameters  p;
        p.type          = ProjectionType::TRANSVERSE_MERCATOR;
        p.name          = "local";
        p.lon0          = LOCAL_LONGITUDE;
        p.falseNorthing = -MapProjection(p, ell).forward(LOCAL_LATITUDE, LOCAL_LONGITUDE).northing;
        p.falseEasting   = origin.x();
        p.falseNorthing += origin.y();
        d.projection.emplace(p, ell);
    } else if (c.coordinates == "utm") {
        d.projection.emplace(utmParameters(std::abs(c.utmZone), c.utmZone < 0), ell);
    } else if (c.coordinates == "jtsk") {
        d.jtsk.emplace(jtskRealisationFromString(c.jtsk), !south);
    }
    if (c.heights != "ellipsoidal") d.heights.emplace(heightReferenceFromString(c.heights));
    return d;
}

} // namespace

SpatialFrame::SpatialFrame(const NetworkConfig& cfg, const std::vector<Eigen::Vector3d>& given)
    : m_isLocal(cfg.spatial.coordinates == "local")
    , m_south(cfg.planeAxes == "yx")
    , m_system(systemOf(cfg.spatial))
    , m_definition(definitionOf(cfg, given))
    , m_toEcef(m_system, InputCoordSystem::ECEF, loki::math::makeEllipsoid("GRS80"), {},
               RefBody::ELLIPSOID, m_definition)
    , m_fromEcef(InputCoordSystem::ECEF, m_system, loki::math::makeEllipsoid("GRS80"), {},
                 RefBody::ELLIPSOID, {}, m_definition)
{
    if (!m_isLocal) return;
    m_meanHeight = middle(given, m_south).z();
    m_vectorAxes = ecefEnuRotMat(LOCAL_LATITUDE, LOCAL_LONGITUDE);
    if (m_south) m_vectorAxes.topRows<2>() *= -1.0;
}

Eigen::Vector3d SpatialFrame::toEcef(const Eigen::Vector3d& coordinates) const
{
    Eigen::Vector3d p = coordinates;
    if (m_isLocal) p = turned(p, m_south) - Eigen::Vector3d(0.0, 0.0, m_meanHeight);
    return m_toEcef.convert(p, Eigen::Matrix3d::Zero()).position;
}

Eigen::Vector3d SpatialFrame::fromEcef(const Eigen::Vector3d& ecef) const
{
    const Eigen::Vector3d p = m_fromEcef.convert(ecef, Eigen::Matrix3d::Zero()).position;
    return m_isLocal ? turned(p + Eigen::Vector3d(0.0, 0.0, m_meanHeight), m_south) : p;
}

std::array<std::string, 3> SpatialFrame::vectorNames() const
{
    if (!m_isLocal) return {"X", "Y", "Z"};
    if (m_south) return {"Y", "X", "U"};
    return {"E", "N", "U"};
}

std::array<std::string, 3> SpatialFrame::names() const
{
    const std::string height = m_definition.heights || m_isLocal ? "H" : "h";
    if (m_system == InputCoordSystem::ECEF) return {"X", "Y", "Z"};
    if (isAngular()) return {"lat", "lon", height};
    if (m_south && (m_isLocal || m_definition.jtsk)) return {"Y", "X", height};
    return {"E", "N", height};
}

std::string SpatialFrame::description() const
{
    std::string name = m_isLocal                ? "local plan and heights"
                       : m_definition.jtsk       ? m_definition.jtsk->name()
                       : m_definition.projection ? m_definition.projection->parameters().name
                       : isAngular()             ? "latitude and longitude"
                                                 : "geocentric X, Y, Z";
    if (m_isLocal || m_system == InputCoordSystem::ECEF) return name;
    return name + ", heights " + (m_definition.heights ? m_definition.heights->name() : "ellipsoidal");
}

std::function<double(double, double)> SpatialFrame::geoidHeight() const
{
    if (!m_definition.heights) return {};
    return [heights = *m_definition.heights](double lat, double lon) { return heights.anomaly(lat, lon); };
}

} // namespace loki::geodesy
