#include <loki/geodesy/geodesyAnalyzer.hpp>

#include <loki/core/exceptions.hpp>
#include <loki/core/logger.hpp>
#include <loki/geodesy/coordConverter.hpp>
#include <loki/geodesy/geodesicAccuracy.hpp>
#include <loki/geodesy/propagationCheck.hpp>
#include <loki/io/csvTable.hpp>
#include <loki/math/errorEllipse.hpp>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <limits>
#include <numbers>
#include <sstream>

using namespace loki;
using namespace loki::math;

namespace loki::geodesy {

namespace {

constexpr double RAD2DEG       = 180.0 / std::numbers::pi;
constexpr double DEG2ARCSEC    = 3600.0;
constexpr double MAX_SIGMA_DEG = 1.0;   // larger errors of an azimuth are not linear any more
constexpr int    DEG_DECIMALS  = 10;    // 0.01 mm on the Earth surface
constexpr int    M_DECIMALS    = 4;

std::string fixed(double v, int decimals)
{
    if (std::isnan(v)) return "-";
    std::ostringstream o;
    o << std::fixed << std::setprecision(decimals) << v;
    return o.str();
}

/// Column of a CSV table, one value from each item.
template <typename Item, typename Value>
std::vector<double> column(const std::vector<Item>& items, Value value)
{
    std::vector<double> v;
    v.reserve(items.size());
    for (const Item& item : items) v.push_back(value(item));
    return v;
}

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
    if (result.points.size() < 2) {
        throw DataException("GeodesyAnalyzer: a distance needs at least two points.");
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
    _writeProtocol(result);
    _writeCsv(result, loadResult.filePath.stem().string());
    return result;
}

// -----------------------------------------------------------------------------
//  Protocol
// -----------------------------------------------------------------------------

void GeodesyAnalyzer::_writeProtocol(const GeodesyResult& result) const
{
    std::filesystem::create_directories(m_cfg.protocolsDir);
    const std::filesystem::path path = m_cfg.protocolsDir / "geodesy_protocol.txt";
    std::ofstream f(path);
    if (!f.is_open()) throw IoException("GeodesyAnalyzer: cannot write " + path.string());

    const GeodesyConfig& c      = m_cfg.geodesy;
    const bool           direct = c.task == "direct";
    const std::string    rule(100, '=');
    const auto cell = [&f](int width, const std::string& text) { f << std::setw(width) << text; };

    f << std::left << rule << "\n  LOKI GEODESY PROTOCOL\n" << rule << "\n"
      << "  Task         : " << (direct ? "direct (end point from azimuth and distance)"
                                        : "inverse (distance and azimuths between points)") << "\n"
      << "  Input system : " << systemName(inputCoordSystemFromString(c.input.coordSystem)) << "\n"
      << "  Ellipsoid    : " << c.ellipsoid << "\n"
      << "  Method       : " << (c.distanceMethod == "haversine"
                                 ? "haversine (great circle on a sphere, R = 6371008.8 m)"
                                 : "karney (geodesic on the ellipsoid)") << "\n"
      << "  Points       : " << result.points.size() << "\n"
      << "  Distances are on the " << (c.distanceMethod == "haversine" ? "sphere" : "ellipsoid")
      << ", not in the terrain. Azimuths are from the north clockwise.\n";

    f << "\n" << (direct ? "START POINTS" : "POINTS") << "\n\n  ";
    cell(8, "point"); cell(18, "lat [deg]"); cell(18, "lon [deg]"); cell(14, "h [m]");
    if (result.hasAccuracy) { cell(14, "sigma N [m]"); cell(14, "sigma E [m]"); }
    f << "\n  " << std::string(result.hasAccuracy ? 86 : 58, '-') << "\n";
    for (std::size_t i = 0; i < result.points.size(); ++i) {
        const GeodesyPoint& p = result.points[i];
        f << "  ";
        cell(8, std::to_string(i + 1));
        cell(18, fixed(p.position.lat, DEG_DECIMALS));
        cell(18, fixed(p.position.lon, DEG_DECIMALS));
        cell(14, fixed(p.position.h, M_DECIMALS));
        if (result.hasAccuracy) {
            cell(14, fixed(std::sqrt(p.covariance(0, 0)), M_DECIMALS));
            cell(14, fixed(std::sqrt(p.covariance(1, 1)), M_DECIMALS));
        }
        f << "\n";
    }

    if (direct) {
        f << "\nEND POINTS\n\n  ";
        cell(8, "point"); cell(18, "azimuth [deg]"); cell(18, "distance [m]");
        cell(18, "lat [deg]"); cell(18, "lon [deg]"); f << "azimuth back [deg]\n  "
          << std::string(98, '-') << "\n";
        for (std::size_t i = 0; i < result.ends.size(); ++i) {
            const DirectPointResult& r = result.ends[i];
            f << "  ";
            cell(8, std::to_string(i + 1));
            cell(18, fixed(r.azimuthDeg, DEG_DECIMALS));
            cell(18, fixed(r.distance, M_DECIMALS));
            cell(18, fixed(r.end.lat2, DEG_DECIMALS));
            cell(18, fixed(r.end.lon2, DEG_DECIMALS));
            f << fixed(r.end.azimuthRev, DEG_DECIMALS) << "\n";
        }
        if (result.hasAccuracy) {
            f << "\nACCURACY OF THE END POINTS\n"
              << "  Error ellipse at " << fixed(100.0 * c.confidenceLevel, 1)
              << " %: semi-axes a, b and the azimuth of a.\n\n  ";
            cell(8, "point"); cell(16, "sigma az [\"]"); cell(16, "sigma dist [m]");
            cell(14, "sigma N [m]"); cell(14, "sigma E [m]"); cell(12, "a [m]"); cell(12, "b [m]");
            f << "az. of a\n  " << std::string(98, '-') << "\n";
            for (std::size_t i = 0; i < result.ends.size(); ++i) {
                const DirectPointResult& r = result.ends[i];
                f << "  ";
                cell(8, std::to_string(i + 1));
                cell(16, fixed(r.sigmaAzimuth * DEG2ARCSEC, 3));
                cell(16, fixed(r.sigmaDistance, M_DECIMALS));
                cell(14, fixed(std::sqrt(r.covariance(0, 0)), M_DECIMALS));
                cell(14, fixed(std::sqrt(r.covariance(1, 1)), M_DECIMALS));
                cell(12, fixed(r.ellipseA, M_DECIMALS));
                cell(12, fixed(r.ellipseB, M_DECIMALS));
                f << fixed(r.ellipseAzimuthDeg, 2) << "\n";
            }
        }
    } else {
        const auto pair = [](std::size_t i) {
            return std::to_string(i + 1) + " - " + std::to_string(i + 2);
        };
        f << "\nDISTANCES AND AZIMUTHS\n\n  ";
        cell(14, "from - to"); cell(18, "distance [m]"); cell(18, "azimuth [deg]");
        f << "azimuth back [deg]\n  " << std::string(68, '-') << "\n";
        for (std::size_t i = 0; i < result.lines.size(); ++i) {
            const GeodesicResult& g = result.lines[i].geodesic;
            f << "  ";
            cell(14, pair(i));
            cell(18, fixed(g.distance, M_DECIMALS));
            cell(18, fixed(g.azimuthFwd, DEG_DECIMALS));
            f << fixed(g.azimuthRev, DEG_DECIMALS) << "\n";
        }
        if (result.hasAccuracy) {
            f << "\nACCURACY OF THE DISTANCES AND AZIMUTHS\n"
              << "  Standard deviations. The errors of the two points are taken as independent.\n\n  ";
            cell(14, "from - to"); cell(18, "distance [m]"); cell(18, "azimuth [\"]");
            f << "azimuth back [\"]\n  " << std::string(68, '-') << "\n";
            for (std::size_t i = 0; i < result.lines.size(); ++i) {
                const GeodLineResult& l = result.lines[i];
                f << "  ";
                cell(14, pair(i));
                cell(18, fixed(l.sigmaDistance, M_DECIMALS));
                cell(18, fixed(l.sigmaAzimuthFwd * DEG2ARCSEC, 3));
                f << fixed(l.sigmaAzimuthRev * DEG2ARCSEC, 3) << "\n";
            }
        }
    }
    f << "\n" << rule << "\n";
    LOKI_INFO("GeodesyAnalyzer: protocol written to " + path.string());
}

// -----------------------------------------------------------------------------
//  CSV
// -----------------------------------------------------------------------------

void GeodesyAnalyzer::_writeCsv(const GeodesyResult& result, const std::string& dataset) const
{
    const std::string  base = "geodesy_" + dataset + "_";
    loki::io::CsvTable table;
    std::vector<double> id;
    for (std::size_t i = 0; i < std::max(result.lines.size(), result.ends.size()); ++i) {
        id.push_back(static_cast<double>(i + 1));
    }

    if (m_cfg.geodesy.task == "direct") {
        using P = GeodesyPoint;
        using D = DirectPointResult;
        const auto& ends = result.ends;
        table.add("point", id);
        table.add("start_lat_deg", column(result.points, [](const P& p) { return p.position.lat; }));
        table.add("start_lon_deg", column(result.points, [](const P& p) { return p.position.lon; }));
        table.add("azimuth_deg", column(ends, [](const D& d) { return d.azimuthDeg; }));
        table.add("distance_m", column(ends, [](const D& d) { return d.distance; }));
        table.add("end_lat_deg", column(ends, [](const D& d) { return d.end.lat2; }));
        table.add("end_lon_deg", column(ends, [](const D& d) { return d.end.lon2; }));
        table.add("azimuth_rev_deg", column(ends, [](const D& d) { return d.end.azimuthRev; }));
        if (result.hasAccuracy) {
            table.add("sigma_north_m",
                      column(ends, [](const D& d) { return std::sqrt(d.covariance(0, 0)); }));
            table.add("sigma_east_m",
                      column(ends, [](const D& d) { return std::sqrt(d.covariance(1, 1)); }));
            table.add("cov_north_east_m2",
                      column(ends, [](const D& d) { return d.covariance(0, 1); }));
            table.add("ellipse_a_m", column(ends, [](const D& d) { return d.ellipseA; }));
            table.add("ellipse_b_m", column(ends, [](const D& d) { return d.ellipseB; }));
            table.add("ellipse_azimuth_deg",
                      column(ends, [](const D& d) { return d.ellipseAzimuthDeg; }));
            table.add("confidence", m_cfg.geodesy.confidenceLevel);
        }
    } else {
        using L = GeodLineResult;
        const auto& lines = result.lines;
        table.add("pair", id);
        table.add("distance_m", column(lines, [](const L& l) { return l.geodesic.distance; }));
        table.add("azimuth_fwd_deg",
                  column(lines, [](const L& l) { return l.geodesic.azimuthFwd; }));
        table.add("azimuth_rev_deg",
                  column(lines, [](const L& l) { return l.geodesic.azimuthRev; }));
        if (result.hasAccuracy) {
            table.add("sigma_distance_m", column(lines, [](const L& l) { return l.sigmaDistance; }));
            table.add("sigma_azimuth_fwd_arcsec",
                      column(lines, [](const L& l) { return l.sigmaAzimuthFwd * DEG2ARCSEC; }));
            table.add("sigma_azimuth_rev_arcsec",
                      column(lines, [](const L& l) { return l.sigmaAzimuthRev * DEG2ARCSEC; }));
        }
    }
    table.addText("method", {m_cfg.geodesy.distanceMethod});
    table.write(m_cfg.csvDir
                / (base + (m_cfg.geodesy.task == "direct" ? "direct.csv" : "distances.csv")));
}

} // namespace loki::geodesy
