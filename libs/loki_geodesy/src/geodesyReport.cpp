/**
 * @file geodesyReport.cpp
 * @brief Protocol and CSV files of GeodesyAnalyzer.
 */
#include <loki/geodesy/geodesyAnalyzer.hpp>

#include <loki/core/exceptions.hpp>
#include <loki/core/logger.hpp>
#include <loki/geodesy/coordConverter.hpp>
#include <loki/io/csvTable.hpp>

#include <cmath>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <sstream>

using namespace loki;

namespace loki::geodesy {

namespace {

constexpr double DEG2ARCSEC       = 3600.0;
constexpr double M2_IN_HA         = 1.0e4;
constexpr int    DEG_DECIMALS     = 10;    // 0.01 mm on the Earth surface
constexpr int    AZIMUTH_DECIMALS = 6;
constexpr int    M_DECIMALS       = 4;
constexpr int    AREA_DECIMALS    = 3;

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
    const std::string    title  =
        direct                ? "direct (end point from azimuth and distance)"
        : c.task == "line"    ? "line (geodesic and loxodrome between points)"
        : c.task == "polygon" ? "polygon (area and perimeter)"
                              : "inverse (distance and azimuths between points)";
    const std::string    rule(100, '=');
    const auto cell = [&f](int width, const std::string& text) { f << std::setw(width) << text; };

    f << std::left << rule << "\n  LOKI GEODESY PROTOCOL\n" << rule << "\n"
      << "  Task         : " << title << "\n"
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

    const auto pair = [](std::size_t i) {
        return std::to_string(i + 1) + " - " + std::to_string(i + 2);
    };
    if (c.task == "line") {
        f << "\nGEODESIC AND LOXODROME\n"
          << "  Geodesic: the shortest line, its azimuth changes. Loxodrome: a constant azimuth.\n\n  ";
        cell(14, "from - to"); cell(18, "geodesic [m]"); cell(18, "loxodrome [m]");
        cell(16, "longer by [m]"); cell(16, "azimuth geod."); f << "azimuth lox. [deg]\n  "
          << std::string(98, '-') << "\n";
        for (std::size_t i = 0; i < result.comparisons.size(); ++i) {
            const LineComparison& l = result.comparisons[i];
            f << "  ";
            cell(14, pair(i));
            cell(18, fixed(l.geodesic.distance, M_DECIMALS));
            cell(18, fixed(l.loxodromeLength, M_DECIMALS));
            cell(16, fixed(l.loxodromeLength - l.geodesic.distance, M_DECIMALS));
            cell(16, fixed(l.geodesic.azimuthFwd, AZIMUTH_DECIMALS));
            f << fixed(l.loxodromeAzimuth, AZIMUTH_DECIMALS) << "\n";
        }
        f << "\n  " << c.linePoints << " points of each line are in the file _line_points.csv.\n";
    } else if (result.polygon) {
        const PolygonComparison& p = *result.polygon;
        f << "\nSIDES\n\n  ";
        cell(14, "from - to"); cell(18, "length [m]"); f << "azimuth [deg]\n  "
          << std::string(50, '-') << "\n";
        for (std::size_t i = 0; i < p.polygon.sides.size(); ++i) {
            f << "  ";
            cell(14, std::to_string(i + 1) + " - "
                     + std::to_string((i + 1) % p.polygon.sides.size() + 1));
            cell(18, fixed(p.polygon.sides[i].distance, M_DECIMALS));
            f << fixed(p.polygon.sides[i].azimuthFwd, AZIMUTH_DECIMALS) << "\n";
        }
        const auto line = [&](const std::string& name, const std::string& value) {
            f << "  "; cell(34, name); f << value << "\n";
        };
        f << "\nPOLYGON\n\n";
        line("Vertices", std::to_string(result.points.size())
                         + (p.polygon.clockwise ? ", clockwise" : ", anticlockwise"));
        line("Perimeter", fixed(p.polygon.perimeter, M_DECIMALS) + " m");
        if (result.hasAccuracy) line("  standard deviation", fixed(p.sigmaPerimeter, M_DECIMALS) + " m");
        line("Area", fixed(p.polygon.area, AREA_DECIMALS) + " m^2 = "
                     + fixed(p.polygon.area / M2_IN_HA, 6) + " ha");
        if (result.hasAccuracy) line("  standard deviation", fixed(p.sigmaArea, AREA_DECIMALS) + " m^2");
        if (!p.planeName.empty()) {
            const double d = p.planeArea - p.polygon.area;
            line("Area in " + p.planeName, fixed(p.planeArea, AREA_DECIMALS) + " m^2");
            line("  map minus ellipsoid", fixed(d, AREA_DECIMALS) + " m^2"
                 + (p.polygon.area > 0.0 ? " = " + fixed(d / p.polygon.area * 1.0e6, 1) + " ppm" : ""));
            f << "  1 ppm = 1 m^2 per km^2. The sides are straight lines on the map and geodesics on\n"
              << "  the ellipsoid, for long sides a part of the difference comes from that.\n";
        }
        f << "  The area is on the ellipsoid. In the terrain at the height h it is larger by 2 h / R,\n"
          << "  i.e. 31 ppm for each 100 m.\n";
    } else if (direct) {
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
    const std::string& task = m_cfg.geodesy.task;
    loki::io::CsvTable table;
    std::vector<double> id;
    const std::size_t rows = task == "inverse" ? result.lines.size()
                           : task == "line"    ? result.comparisons.size() : result.points.size();
    for (std::size_t i = 0; i < rows; ++i) id.push_back(static_cast<double>(i + 1));

    std::string kind = "distances";
    if (task == "line") {
        kind = "lines";
        using C = LineComparison;
        const auto& lines = result.comparisons;
        table.add("pair", id);
        table.add("geodesic_m", column(lines, [](const C& l) { return l.geodesic.distance; }));
        table.add("loxodrome_m", column(lines, [](const C& l) { return l.loxodromeLength; }));
        table.add("geodesic_azimuth_deg",
                  column(lines, [](const C& l) { return l.geodesic.azimuthFwd; }));
        table.add("loxodrome_azimuth_deg",
                  column(lines, [](const C& l) { return l.loxodromeAzimuth; }));

        std::vector<double> pairs, geodesicM, loxodromeM;
        std::vector<LinePoint> all;
        for (std::size_t i = 0; i < lines.size(); ++i) {
            for (const LinePoint& p : lines[i].points) {
                pairs.push_back(id[i]);
                geodesicM.push_back(p.share * lines[i].geodesic.distance);
                loxodromeM.push_back(p.share * lines[i].loxodromeLength);
                all.push_back(p);
            }
        }
        using L = LinePoint;
        loki::io::CsvTable points;
        points.add("pair", pairs);
        points.add("geodesic_m", geodesicM);
        points.add("geodesic_lat_deg", column(all, [](const L& p) { return p.geodesicLat; }));
        points.add("geodesic_lon_deg", column(all, [](const L& p) { return p.geodesicLon; }));
        points.add("geodesic_azimuth_deg",
                   column(all, [](const L& p) { return p.geodesicAzimuth; }));
        points.add("loxodrome_m", loxodromeM);
        points.add("loxodrome_lat_deg", column(all, [](const L& p) { return p.loxodromeLat; }));
        points.add("loxodrome_lon_deg", column(all, [](const L& p) { return p.loxodromeLon; }));
        points.addText("method", {m_cfg.geodesy.distanceMethod});
        points.write(m_cfg.csvDir / (base + "line_points.csv"));
    } else if (result.polygon) {
        kind = "polygon";
        using P = GeodesyPoint;
        const PolygonComparison& p = *result.polygon;
        table.add("vertex", id);
        table.add("lat_deg", column(result.points, [](const P& v) { return v.position.lat; }));
        table.add("lon_deg", column(result.points, [](const P& v) { return v.position.lon; }));
        table.add("side_m",
                  column(p.polygon.sides, [](const GeodesicResult& g) { return g.distance; }));
        table.add("side_azimuth_deg",
                  column(p.polygon.sides, [](const GeodesicResult& g) { return g.azimuthFwd; }));
        if (!p.planeName.empty()) {
            table.add("plane_1_m", column(p.plane, [](const Eigen::Vector2d& v) { return v.x(); }));
            table.add("plane_2_m", column(p.plane, [](const Eigen::Vector2d& v) { return v.y(); }));
        }
        table.add("area_m2", p.polygon.area);
        table.add("perimeter_m", p.polygon.perimeter);
        if (result.hasAccuracy) {
            table.add("sigma_area_m2", p.sigmaArea);
            table.add("sigma_perimeter_m", p.sigmaPerimeter);
        }
        if (!p.planeName.empty()) {
            table.addText("plane", {p.planeName});
            table.add("plane_area_m2", p.planeArea);
        }
    } else if (task == "direct") {
        kind = "direct";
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
    table.write(m_cfg.csvDir / (base + kind + ".csv"));
}

} // namespace loki::geodesy
