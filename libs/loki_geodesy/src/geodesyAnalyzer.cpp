#include <loki/geodesy/geodesyAnalyzer.hpp>
#include <loki/geodesy/coordConverter.hpp>
#include <loki/geodesy/coordTransform.hpp>
#include <loki/geodesy/geodesicLine.hpp>
#include <loki/core/exceptions.hpp>
#include <loki/core/logger.hpp>
#include <loki/io/csvTable.hpp>

#include <Eigen/Dense>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <string>
#include <vector>

using namespace loki::geodesy;
using namespace loki::math;

// ---------------------------------------------------------------------------
// String parsers
// ---------------------------------------------------------------------------

DistanceMethod loki::geodesy::distanceMethodFromString(const std::string& s)
{
    if (s == "vincenty")  return DistanceMethod::VINCENTY;
    if (s == "haversine") return DistanceMethod::HAVERSINE;
    throw loki::ConfigException("Unknown distance method: " + s);
}

// ---------------------------------------------------------------------------
// Local helpers (file-scope only)
// ---------------------------------------------------------------------------

namespace {

// Build GeodPoint from the three separate origin doubles in GeodesyConfig
GeodPoint originFromCfg(const GeodesyConfig& cfg) noexcept
{
    return { cfg.enuOriginLat, cfg.enuOriginLon, cfg.enuOriginH };
}

} // anonymous namespace

// ---------------------------------------------------------------------------
// Constructor
// ---------------------------------------------------------------------------

GeodesyAnalyzer::GeodesyAnalyzer(const GeodesyConfig& cfg)
    : m_cfg(cfg)
    , m_ell(makeEllipsoid(cfg.ellipsoidModel))
{}

// ---------------------------------------------------------------------------
// _geodetic
// ---------------------------------------------------------------------------

std::vector<GeodPoint> GeodesyAnalyzer::_geodetic(const loki::io::GeodesyLoadResult& ds) const
{
    const CoordConverter converter(inputCoordSystemFromString(m_cfg.inputSystem),
                                   InputCoordSystem::GEOD, m_ell, originFromCfg(m_cfg));
    std::vector<GeodPoint> points;
    points.reserve(ds.positions.size());
    for (const Eigen::VectorXd& p : ds.positions) {
        const Eigen::VectorXd g =
            converter.convert(p, Eigen::MatrixXd::Zero(p.size(), p.size())).position;
        points.push_back({ g(0), g(1), g(2) });
    }
    return points;
}

// ---------------------------------------------------------------------------
// _computeDistances
// ---------------------------------------------------------------------------

std::vector<GeodLineResult>
GeodesyAnalyzer::_computeDistances(const std::vector<GeodPoint>& points) const
{
    std::vector<GeodLineResult> results;
    for (std::size_t i = 0; i + 1 < points.size(); ++i) {
        const GeodPoint& a = points[i];
        const GeodPoint& b = points[i + 1];

        GeodLineResult lr;
        lr.ellipsoidName = m_cfg.ellipsoidName;
        if (m_cfg.distMethod == DistanceMethod::VINCENTY) {
            lr.geodesic = vincentyInverse(a.lat, a.lon, b.lat, b.lon, m_ell);
            lr.method = "vincenty";
        } else {
            lr.geodesic = haversine(a.lat, a.lon, b.lat, b.lon);
            lr.method = "haversine";
        }
        results.push_back(lr);
    }
    return results;
}

// ---------------------------------------------------------------------------
// _writeProtocol
// ---------------------------------------------------------------------------

void GeodesyAnalyzer::_writeProtocol(const GeodesyResult& result) const
{
    std::filesystem::create_directories(m_cfg.protocolDir);
    const std::string path = m_cfg.protocolDir + "/geodesy_protocol.txt";

    std::ofstream f(path);
    if (!f.is_open())
        throw loki::IoException(
            "GeodesyAnalyzer: cannot write protocol to " + path);

    f << std::fixed << std::setprecision(9);
    f << "================================================================================\n";
    f << "  LOKI GEODESY PROTOCOL\n";
    f << "================================================================================\n";
    f << "  Ellipsoid    : " << m_cfg.ellipsoidName << "\n";
    f << "  Input system : "
      << systemName(inputCoordSystemFromString(m_cfg.inputSystem)) << "\n";
    f << "  Points       : " << result.points.size() << "\n";
    f << "--------------------------------------------------------------------------------\n";
    f << "\nPOINTS\n\n";
    f << "  " << std::left << std::setw(7) << "point" << std::setw(18) << "lat [deg]"
      << std::setw(18) << "lon [deg]" << "h [m]\n";
    f << "  " << std::string(55, '-') << "\n";
    for (std::size_t i = 0; i < result.points.size(); ++i) {
        const GeodPoint& p = result.points[i];
        f << "  " << std::setw(7) << i + 1 << std::setw(18) << p.lat << std::setw(18) << p.lon
          << std::setprecision(4) << p.h << std::setprecision(9) << "\n";
    }

    f << "\nGEODESIC DISTANCES\n\n";
    f << "  " << std::setw(12) << "from - to" << std::setw(18) << "distance [m]"
      << std::setw(18) << "az_fwd [deg]" << std::setw(18) << "az_rev [deg]" << "method\n";
    f << "  " << std::string(76, '-') << "\n";
    for (std::size_t i = 0; i < result.lines.size(); ++i) {
        const GeodLineResult& lr = result.lines[i];
        const std::string pair = std::to_string(i + 1) + " - " + std::to_string(i + 2);
        f << "  " << std::setw(12) << pair << std::setprecision(4)
          << std::setw(18) << lr.geodesic.distance << std::setprecision(9)
          << std::setw(18) << lr.geodesic.azimuthFwd
          << std::setw(18) << lr.geodesic.azimuthRev << lr.method << "\n";
    }
    f << "\n================================================================================\n";

    LOKI_INFO("GeodesyAnalyzer: protocol written to " + path);
}

// ---------------------------------------------------------------------------
// run()
// ---------------------------------------------------------------------------

GeodesyResult GeodesyAnalyzer::run(const loki::io::GeodesyLoadResult& loadResult) const
{
    LOKI_INFO("GeodesyAnalyzer: " + std::to_string(loadResult.positions.size()) + " points");
    if (loadResult.positions.size() < 2)
        throw loki::DataException("GeodesyAnalyzer: a distance needs at least two points.");

    GeodesyResult result;
    result.points = _geodetic(loadResult);
    result.lines  = _computeDistances(result.points);

    _writeProtocol(result);
    _writeCsv(result, loadResult.filePath.stem().string());
    return result;
}

// ---------------------------------------------------------------------------
// _writeCsv
// ---------------------------------------------------------------------------

void GeodesyAnalyzer::_writeCsv(const GeodesyResult& result,
                                 const std::string&   datasetName) const
{
    std::vector<double> pair, distance, azFwd, azRev;
    for (std::size_t i = 0; i < result.lines.size(); ++i) {
        pair.push_back(static_cast<double>(i + 1));
        distance.push_back(result.lines[i].geodesic.distance);
        azFwd.push_back(result.lines[i].geodesic.azimuthFwd);
        azRev.push_back(result.lines[i].geodesic.azimuthRev);
    }
    loki::io::CsvTable table;
    table.add("pair", pair);
    table.add("distance_m", distance);
    table.add("azimuth_fwd_deg", azFwd);
    table.add("azimuth_rev_deg", azRev);
    table.addText("method", {result.lines.front().method});
    const std::filesystem::path dir = m_cfg.csvDir;
    table.write(dir / ("geodesy_" + datasetName + "_distances.csv"));
}
