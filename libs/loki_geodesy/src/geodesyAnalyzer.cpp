#include <loki/geodesy/geodesyAnalyzer.hpp>

#include <loki/core/exceptions.hpp>
#include <loki/core/logger.hpp>
#include <loki/geodesy/coordConverter.hpp>
#include <loki/geodesy/geodesicAccuracy.hpp>
#include <loki/geodesy/loxodrome.hpp>
#include <loki/geodesy/propagationCheck.hpp>
#include <loki/geodesy/transformConfig.hpp>
#include <loki/math/errorEllipse.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>

using namespace loki;
using namespace loki::math;

namespace loki::geodesy {

namespace {

constexpr double RAD2DEG       = 180.0 / std::numbers::pi;
constexpr double DEG2ARCSEC    = 3600.0;
constexpr std::size_t MAX_CROSSING_TEST = 5000;   // the test compares all pairs of sides
constexpr double MAX_SIGMA_DEG = 1.0;   // larger errors of an azimuth are not linear any more

} // namespace

GeodesyAnalyzer::GeodesyAnalyzer(const GeodesyAppConfig& cfg)
    : m_cfg(cfg)
    , m_ell(makeEllipsoid(cfg.geodesy.ellipsoid))
    , m_body(cfg.geodesy.distanceMethod == "haversine" ? meanSphere() : m_ell)
{}

// -----------------------------------------------------------------------------
//  Computation
// -----------------------------------------------------------------------------

std::vector<GeodesyPoint> GeodesyAnalyzer::_points(const loki::io::GeodesyLoadResult& data) const
{
    const GeodesyConfig&   c      = m_cfg.geodesy;
    const InputCoordSystem system = inputCoordSystemFromString(c.input.coordSystem);
    const CoordConverter   converter(system, InputCoordSystem::GEOD, m_ell,
                                     {c.enuOrigin.lat, c.enuOrigin.lon, c.enuOrigin.h});
    std::vector<GeodesyPoint> points;
    points.reserve(data.positions.size());
    for (std::size_t i = 0; i < data.positions.size(); ++i) {
        const Eigen::VectorXd& position = data.positions[i];
        try {
            Eigen::MatrixXd covariance = Eigen::MatrixXd::Zero(position.size(), position.size());
            if (!data.covariances.empty()) {
                covariance = covarianceInPositionUnits(data.covariances[i], system, position,
                                                       c.lengthUnit, c.angleUnit, m_ell);
                (void)covarianceFactor(covariance);         // refuses an invalid matrix
            }
            const StateWithCovariance g = converter.convert(position, covariance);
            GeodesyPoint p;
            p.position = {g.position(0), g.position(1), g.position(2)};
            // The lines are on the ellipsoid, so are the errors of their ends.
            Eigen::VectorXd onEllipsoid = g.position;
            onEllipsoid(2) = 0.0;
            p.covariance = covarianceInMetres(g.covariance, InputCoordSystem::GEOD, onEllipsoid,
                                              m_ell).topLeftCorner<2, 2>();
            points.push_back(p);
        } catch (const DataException& ex) {
            throw DataException("Point " + std::to_string(i + 1) + ": " + ex.what());
        }
    }
    return points;
}

GeodLineResult GeodesyAnalyzer::_line(const GeodesyPoint& a, const GeodesyPoint& b,
                                      bool hasAccuracy) const
{
    GeodLineResult r;
    r.geodesic = geodesicInverse(a.position.lat, a.position.lon, b.position.lat, b.position.lon,
                                 m_body);
    if (!hasAccuracy) return r;
    try {
        const InverseJacobian j =
            inverseJacobian(r.geodesic, a.position.lat, b.position.lat, m_body);
        Eigen::Matrix4d covariance = Eigen::Matrix4d::Zero();
        covariance.topLeftCorner<2, 2>()     = a.covariance;
        covariance.bottomRightCorner<2, 2>() = b.covariance;
        const Eigen::Vector3d sigma =
            (j * covariance * j.transpose()).diagonal().cwiseMax(0.0).cwiseSqrt();
        r.sigmaDistance   = sigma(0);
        r.sigmaAzimuthFwd = sigma(1) * RAD2DEG;
        r.sigmaAzimuthRev = sigma(2) * RAD2DEG;
    } catch (const DataException& ex) {
        LOKI_WARNING(std::string("GeodesyAnalyzer: ") + ex.what());
        r.sigmaDistance = r.sigmaAzimuthFwd = r.sigmaAzimuthRev =
            std::numeric_limits<double>::quiet_NaN();
    }
    return r;
}

DirectPointResult GeodesyAnalyzer::_end(const GeodesyPoint& start, const Eigen::VectorXd& measured,
                                        const Eigen::VectorXd& sigma) const
{
    DirectPointResult r;
    r.azimuthDeg    = measured(0);
    r.distance      = measured(1);
    r.sigmaAzimuth  = sigma(0) / DEG2ARCSEC;
    r.sigmaDistance = sigma(1) * metresPerLengthUnit(m_cfg.geodesy.lengthUnit);
    r.end = geodesicDirect(start.position.lat, start.position.lon, r.azimuthDeg, r.distance, m_body);
    if (start.covariance.isZero(0.0) && sigma.isZero(0.0)) return r;

    const DirectJacobian j = directJacobian(r.end, start.position.lat, r.azimuthDeg, m_body);
    Eigen::Matrix4d covariance = Eigen::Matrix4d::Zero();
    covariance.topLeftCorner<2, 2>() = start.covariance;
    covariance(2, 2) = std::pow(r.sigmaAzimuth / RAD2DEG, 2);
    covariance(3, 3) = std::pow(r.sigmaDistance, 2);
    r.covariance = j * covariance * j.transpose();

    const ErrorEllipse e = errorEllipse(r.covariance);
    const double       k = confidenceScale(m_cfg.geodesy.confidenceLevel, 2);
    r.ellipseA          = k * e.a;
    r.ellipseB          = k * e.b;
    r.ellipseAzimuthDeg = std::fmod(e.angleRad * RAD2DEG + 180.0, 180.0);   // north is first
    return r;
}

LineComparison GeodesyAnalyzer::_comparison(const GeodesyPoint& a, const GeodesyPoint& b) const
{
    LineComparison r;
    r.geodesic = _line(a, b, false).geodesic;
    const Loxodrome loxodrome(a.position.lat, a.position.lon, b.position.lat, b.position.lon,
                              m_body);
    r.loxodromeLength  = loxodrome.length();
    r.loxodromeAzimuth = loxodrome.azimuthDeg();

    const int last = m_cfg.geodesy.linePoints - 1;
    r.points.reserve(static_cast<std::size_t>(last) + 1);
    for (int i = 0; i <= last; ++i) {
        const double         share = static_cast<double>(i) / last;
        const DirectResult   g     = geodesicDirect(a.position.lat, a.position.lon,
                                                    r.geodesic.azimuthFwd,
                                                    share * r.geodesic.distance, m_body);
        const LoxodromePoint l     = loxodrome.point(share);
        r.points.push_back({share, g.lat2, g.lon2, std::fmod(g.azimuthRev + 180.0, 360.0),
                            l.lat, l.lon});
    }
    return r;
}

PolygonComparison GeodesyAnalyzer::_polygon(const std::vector<GeodesyPoint>& points,
                                            bool hasAccuracy) const
{
    std::vector<GeodPoint> vertices;
    vertices.reserve(points.size());
    for (const GeodesyPoint& p : points) vertices.push_back(p.position);

    PolygonComparison r;
    r.polygon = geodesicPolygon(vertices, m_body);
    if (hasAccuracy) {
        const auto j            = polygonJacobian(r.polygon, vertices, m_body);
        double     areaVariance = 0.0, lengthVariance = 0.0;
        for (std::size_t i = 0; i < points.size(); ++i) {
            const auto            row = j.row(static_cast<Eigen::Index>(i));
            const Eigen::Vector2d area(row(0), row(1)), length(row(2), row(3));
            areaVariance   += area.dot(points[i].covariance * area);
            lengthVariance += length.dot(points[i].covariance * length);
        }
        r.sigmaArea      = std::sqrt(std::max(areaVariance, 0.0));
        r.sigmaPerimeter = std::sqrt(std::max(lengthVariance, 0.0));
    }

    const std::string& plane = m_cfg.geodesy.polygonPlane;
    if (plane == "none") return r;
    SystemDefinition map;
    InputCoordSystem system = InputCoordSystem::JTSK;
    if (plane == "utm") {
        system = InputCoordSystem::UTM;
        const GeodPoint& first = vertices.front();
        map.projection.emplace(utmParameters(utmZone(first.lat, first.lon), first.lat < 0.0), m_ell);
    } else if (plane == "laea") {
        system = InputCoordSystem::LAEA;
        ProjectionParameters p;                       // ETRS89-LAEA Europe, EPSG:3035
        const TransformLaeaConfig europe;
        p.type          = ProjectionType::LAMBERT_AZIMUTHAL;
        p.name          = "LAEA Europe";
        p.lat0          = europe.lat0;
        p.lon0          = europe.lon0;
        p.falseEasting  = europe.falseEasting;
        p.falseNorthing = europe.falseNorthing;
        map.projection.emplace(p, m_ell);
    } else {
        map.jtsk.emplace(jtskRealisationFromString(plane == "jtsk_sk"     ? "sk"
                                                   : plane == "jtsk_sk03" ? "sk_jtsk03"
                                                                          : "cz"), false);
    }
    r.planeName = map.jtsk ? map.jtsk->name() : map.projection->parameters().name;
    const CoordConverter converter(InputCoordSystem::GEOD, system, m_ell, {}, RefBody::ELLIPSOID,
                                   {}, map);
    for (std::size_t i = 0; i < vertices.size(); ++i) {
        const Eigen::Vector3d g(vertices[i].lat, vertices[i].lon, vertices[i].h);
        try {
            r.plane.push_back(converter.convert(g, Eigen::Matrix3d::Zero()).position.head<2>());
        } catch (const DataException& ex) {
            throw DataException("Point " + std::to_string(i + 1) + ": " + ex.what());
        }
    }
    r.planeArea = planeArea(r.plane);
    return r;
}

GeodesyResult GeodesyAnalyzer::compute(const loki::io::GeodesyLoadResult& loadResult) const
{
    GeodesyResult result;
    result.points      = _points(loadResult);
    result.hasAccuracy = !loadResult.covariances.empty() || !loadResult.measurementSigmas.empty();

    if (m_cfg.geodesy.task == "direct") {
        if (loadResult.measurements.size() != result.points.size()) {
            throw DataException("GeodesyAnalyzer: the direct problem needs an azimuth and a "
                                "distance for each point.");
        }
        for (std::size_t i = 0; i < result.points.size(); ++i) {
            const Eigen::VectorXd sigma = loadResult.measurementSigmas.empty()
                                        ? Eigen::VectorXd::Zero(2)
                                        : loadResult.measurementSigmas[i];
            try {
                result.ends.push_back(_end(result.points[i], loadResult.measurements[i], sigma));
            } catch (const DataException& ex) {
                throw DataException("Point " + std::to_string(i + 1) + ": " + ex.what());
            }
        }
        return result;
    }
    if (m_cfg.geodesy.task == "polygon") {
        // A file may repeat the first vertex at the end.
        const auto same = [](const GeodPoint& a, const GeodPoint& b) {
            return a.lat == b.lat && a.lon == b.lon;
        };
        if (result.points.size() > 1
            && same(result.points.front().position, result.points.back().position)) {
            result.points.pop_back();
        }
        result.polygon = _polygon(result.points, result.hasAccuracy);
        return result;
    }
    if (result.points.size() < 2) {
        throw DataException("GeodesyAnalyzer: a distance needs at least two points.");
    }
    if (m_cfg.geodesy.task == "line") {
        result.hasAccuracy = false;
        for (std::size_t i = 0; i + 1 < result.points.size(); ++i) {
            result.comparisons.push_back(_comparison(result.points[i], result.points[i + 1]));
        }
        return result;
    }
    for (std::size_t i = 0; i + 1 < result.points.size(); ++i) {
        result.lines.push_back(_line(result.points[i], result.points[i + 1], result.hasAccuracy));
    }
    return result;
}

GeodesyResult GeodesyAnalyzer::run(const loki::io::GeodesyLoadResult& loadResult) const
{
    LOKI_INFO("GeodesyAnalyzer: " + std::to_string(loadResult.positions.size())
              + " points, task " + m_cfg.geodesy.task);
    GeodesyResult result = compute(loadResult);

    const auto poor = [](const GeodLineResult& l) {
        return std::max(l.sigmaAzimuthFwd, l.sigmaAzimuthRev) > MAX_SIGMA_DEG;
    };
    const auto tooShort = std::count_if(result.lines.begin(), result.lines.end(), poor);
    if (tooShort > 0) {
        LOKI_WARNING("GeodesyAnalyzer: " + std::to_string(tooShort) + " line(s) have an azimuth "
                     "with an error above 1 deg. The points are too close for their errors and "
                     "the accuracy is only approximate; check length_unit and angle_unit.");
    }
    if (result.polygon && result.points.size() <= MAX_CROSSING_TEST) {
        std::vector<GeodPoint> vertices;
        for (const GeodesyPoint& p : result.points) vertices.push_back(p.position);
        const std::vector<SidePair> crossed = crossedSides(vertices);
        if (!crossed.empty()) {
            LOKI_WARNING("GeodesyAnalyzer: the sides from the points "
                         + std::to_string(crossed.front().first + 1) + " and "
                         + std::to_string(crossed.front().second + 1) + " cross each other ("
                         + std::to_string(crossed.size()) + " crossings). The area is not right; "
                           "check the order of the points.");
        }
    }
    _writeProtocol(result);
    _writeCsv(result, loadResult.filePath.stem().string());
    return result;
}

} // namespace loki::geodesy
