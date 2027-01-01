/**
 * @file miningReport.cpp
 * @brief Protocol and CSV files of MiningAnalyzer.
 */
#include <loki/geodesy/miningAnalyzer.hpp>

#include "reportFormat.hpp"

#include <loki/core/exceptions.hpp>
#include <loki/core/logger.hpp>
#include <loki/io/csvTable.hpp>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iomanip>
#include <numbers>

using namespace loki;
using namespace loki::geodesyreport;

namespace loki::geodesy {

namespace {

constexpr double TO_MM  = 1000.0;       // also of a ratio to mm/m
constexpr double TO_KM  = 1.0e-3;
constexpr double TO_DEG = 180.0 / std::numbers::pi;
const char*      FINAL  = "final";

/// Azimuth from the second axis (north, or south of S-JTSK) to the first one [deg].
double azimuth(const Eigen::Vector2d& d, bool south)
{
    const double a = std::atan2(south ? -d.x() : d.x(), south ? -d.y() : d.y()) * TO_DEG;
    return a < 0.0 ? a + 360.0 : a;
}

double largestStrain(const GroundState& s)
{
    const PrincipalValues p = principalValues(s.strain);
    return std::max(std::abs(p.largest), std::abs(p.smallest));
}

/// Strain in mm/m, without a minus at zero.
std::string strain(double v)
{
    constexpr double HALF_DIGIT = 0.5e-6;
    return fixed(std::abs(v) < HALF_DIGIT ? 0.0 : v * TO_MM, 3);
}

/// Columns common for all tables with states.
void addStates(loki::io::CsvTable& t, const std::vector<GroundState>& states)
{
    const auto add = [&](const std::string& name, const std::function<double(const GroundState&)>& value) {
        std::vector<double> column;
        for (const GroundState& s : states) column.push_back(value(s));
        t.add(name, column);
    };
    add("subsidence_m", [](const GroundState& s) { return s.subsidence; });
    add("tilt_x_mm_m", [](const GroundState& s) { return s.tilt.x() * TO_MM; });
    add("tilt_y_mm_m", [](const GroundState& s) { return s.tilt.y() * TO_MM; });
    add("movement_x_m", [](const GroundState& s) { return s.movement.x(); });
    add("movement_y_m", [](const GroundState& s) { return s.movement.y(); });
    add("strain_largest_mm_m", [](const GroundState& s) { return principalValues(s.strain).largest * TO_MM; });
    add("strain_smallest_mm_m", [](const GroundState& s) { return principalValues(s.strain).smallest * TO_MM; });
    add("curvature_largest_1_km", [](const GroundState& s) { return principalValues(s.curvature).largest / TO_KM; });
    add("curvature_smallest_1_km", [](const GroundState& s) { return principalValues(s.curvature).smallest / TO_KM; });
}

} // namespace

void MiningAnalyzer::_writeProtocol(const MiningData& data, const MiningResult& r) const
{
    std::filesystem::create_directories(m_cfg.protocolsDir);
    const std::filesystem::path path = m_cfg.protocolsDir / ("deformation_" + data.dataset + "_protocol.txt");
    std::ofstream               f(path);
    if (!f.is_open()) throw IoException("MiningAnalyzer: cannot write " + path.string());

    const MiningConfig& c     = m_cfg.deformation.mining;
    const bool          south = m_cfg.deformation.planeAxes == "yx";
    const std::string   rule(120, '=');
    const std::string   line(118, '-');
    const auto cell = [&f](int width, const std::string& text) { f << std::setw(width) << text; };

    f << std::left << rule << "\n  LOKI DEFORMATION PROTOCOL -- SUBSIDENCE OVER A MINE\n" << rule << "\n"
      << "  Panels               : " << c.file << "\n"
      << "  Points               : " << (c.pointsFile.empty() ? "none, only the map" : c.pointsFile) << "\n"
      << "  tan beta             : " << fixed(c.tanBeta, 3) << ", radius of influences = depth / tan beta\n"
      << "  Horizontal factor    : " << fixed(c.horizontalFactor, 3)
      << ", movement = factor x radius x tilt\n"
      << "  Knothe's c           : "
      << (c.timeRate > 0.0 ? fixed(c.timeRate, 3) + " 1/year, half of the subsidence after "
                                 + fixed(std::numbers::ln2 / c.timeRate, 2) + " years, 95 % after "
                                 + fixed(-std::log(0.05) / c.timeRate, 2)
                           : std::string("0, the surface sinks at once")) << "\n";

    f << "\nPANELS\n\n  ";
    cell(16, "name"); cell(15, "thickness [m]"); cell(12, "depth [m]"); cell(12, "radius [m]");
    cell(10, "factor"); cell(24, "largest possible [m]"); cell(13, "start");
    f << "end\n  " << line << "\n";
    for (std::size_t i = 0; i < data.panels.size(); ++i) {
        const MinedPanel& p = data.panels[i];
        f << "  ";
        cell(16, p.name + " "); cell(15, fixed(p.thickness, 2)); cell(12, fixed(p.depth, 1));
        cell(12, fixed(r.radii[i], 1)); cell(10, fixed(p.factor, 3));
        cell(24, fixed(p.factor * p.thickness, 3)); cell(13, data.timed ? dateText(p.start) : "-");
        f << (data.timed ? dateText(p.end) : "-") << "\n";
    }

    f << "\nLARGEST VALUES IN THE MAP\n\n  ";
    cell(14, "date"); cell(18, "subsidence [m]"); cell(14, "tilt [mm/m]"); cell(18, "horizontal [m]");
    cell(20, "extension [mm/m]"); cell(22, "compression [mm/m]");
    f << "sharpest bend, radius [km]\n  " << line << "\n";
    for (std::size_t i = 0; i < r.maps.size(); ++i) {
        const auto largest = [&](const std::function<double(const GroundState&)>& value) {
            double v = 0.0;
            for (const GroundState& s : r.maps[i]) v = std::max(v, value(s));
            return v;
        };
        const double bend = largest([](const GroundState& s) {
            const PrincipalValues p = principalValues(s.curvature);
            return std::max(std::abs(p.largest), std::abs(p.smallest));
        });
        f << "  ";
        cell(14, i < data.dates.size() ? dateText(data.dates[i]) : FINAL);
        cell(18, fixed(largest([](const GroundState& s) { return s.subsidence; }), 3));
        cell(14, fixed(largest([](const GroundState& s) { return s.tilt.norm(); }) * TO_MM, 2));
        cell(18, fixed(largest([](const GroundState& s) { return s.movement.norm(); }), 3));
        cell(20, fixed(largest([](const GroundState& s) { return principalValues(s.strain).largest; }) * TO_MM, 2));
        cell(22, fixed(largest([](const GroundState& s) { return -principalValues(s.strain).smallest; }) * TO_MM, 2));
        f << (bend > 0.0 ? fixed(TO_KM / bend, 1) : "-") << "\n";
    }

    if (!data.ids.empty()) {
        f << "\nPOINTS, FINAL STATE\n"
          << "  Azimuth of the horizontal movement, from the north. The points move to the mined area.\n"
          << "  Strain is horizontal, positive = extension.\n\n  ";
        cell(14, "point"); cell(14, south ? "Y [m]" : "E [m]"); cell(14, south ? "X [m]" : "N [m]");
        cell(16, "subsidence [m]"); cell(13, "tilt [mm/m]"); cell(16, "horizontal [m]"); cell(12, "az. [deg]");
        f << "strain [mm/m]\n  " << line << "\n";
        for (std::size_t i = 0; i < data.ids.size(); ++i) {
            const GroundState&    s = r.points[i];
            const PrincipalValues e = principalValues(s.strain);
            f << "  ";
            cell(14, data.ids[i] + " "); cell(14, fixed(data.points[i].x(), 2));
            cell(14, fixed(data.points[i].y(), 2)); cell(16, fixed(s.subsidence, 4));
            cell(13, fixed(s.tilt.norm() * TO_MM, 3)); cell(16, fixed(s.movement.norm(), 4));
            cell(12, s.movement.norm() > 0.0 ? fixed(azimuth(s.movement, south), 1) : "-");
            f << strain(e.largest) << " / " << strain(e.smallest) << "\n";
        }
    }
    if (!data.ids.empty() && !r.times.empty()) {
        f << "\nPOINTS, LARGEST VALUES DURING THE WHOLE TIME\n"
          << "  The edge of the trough goes over a point with the face, so they can be larger than the final ones.\n\n  ";
        cell(14, "point"); cell(16, "tilt [mm/m]"); cell(14, "date"); cell(18, "strain [mm/m]"); cell(14, "date");
        f << "half of the subsidence\n  " << line << "\n";
        for (std::size_t i = 0; i < data.ids.size(); ++i) {
            const std::vector<GroundState>& h       = r.history[i];
            const auto                      highest = [&](const std::function<double(const GroundState&)>& value) {
                return static_cast<std::size_t>(std::max_element(h.begin(), h.end(),
                    [&](const GroundState& a, const GroundState& b) { return value(a) < value(b); }) - h.begin());
            };
            const std::size_t tilt   = highest([](const GroundState& s) { return s.tilt.norm(); });
            const std::size_t bent   = highest(largestStrain);
            const auto        half   = std::find_if(h.begin(), h.end(), [&](const GroundState& s) {
                return s.subsidence >= 0.5 * r.points[i].subsidence;
            });
            f << "  ";
            cell(14, data.ids[i] + " "); cell(16, fixed(h[tilt].tilt.norm() * TO_MM, 3));
            cell(14, dateText(r.times[tilt])); cell(18, fixed(largestStrain(h[bent]) * TO_MM, 3));
            cell(14, dateText(r.times[bent]));
            f << (half == h.end() ? "-" : dateText(r.times[static_cast<std::size_t>(half - h.begin())])) << "\n";
        }
    }
    f << "\n  The parameters of the rock differ from mine to mine. Find them from levelling over panels that\n"
      << "  are already mined out, otherwise the result is only a rough estimate.\n\n" << rule << "\n";
    LOKI_INFO("MiningAnalyzer: protocol written to " + path.string());
}

void MiningAnalyzer::_writeCsv(const MiningData& data, const MiningResult& r) const
{
    const std::string base      = "deformation_" + data.dataset + "_";
    const std::string axes      = m_cfg.deformation.planeAxes;
    const auto        positions = [](loki::io::CsvTable& t, const std::vector<Eigen::Vector2d>& p) {
        std::vector<double> x, y;
        for (const Eigen::Vector2d& v : p) {
            x.push_back(v.x());
            y.push_back(v.y());
        }
        t.add("x_m", x);
        t.add("y_m", y);
    };
    {
        loki::io::CsvTable           t;
        std::vector<std::string>     dates;
        std::vector<Eigen::Vector2d> nodes;
        std::vector<GroundState>     states;
        for (std::size_t i = 0; i < r.maps.size(); ++i) {
            dates.insert(dates.end(), r.map.size(), i < data.dates.size() ? dateText(data.dates[i]) : FINAL);
            nodes.insert(nodes.end(), r.map.begin(), r.map.end());
            states.insert(states.end(), r.maps[i].begin(), r.maps[i].end());
        }
        t.addText("date", dates);
        positions(t, nodes);
        addStates(t, states);
        t.addText("axes", {axes});
        t.write(m_cfg.csvDir / (base + "ground.csv"));
    }
    {
        loki::io::CsvTable           t;
        std::vector<std::string>     names;
        std::vector<Eigen::Vector2d> vertices;
        for (const MinedPanel& p : data.panels) {
            names.insert(names.end(), p.vertices.size(), p.name);
            vertices.insert(vertices.end(), p.vertices.begin(), p.vertices.end());
        }
        t.addText("panel", names);
        positions(t, vertices);
        t.write(m_cfg.csvDir / (base + "panels.csv"));
    }
    // Tables of an earlier run would not belong here.
    const std::filesystem::path places  = m_cfg.csvDir / (base + "places.csv");
    const std::filesystem::path history = m_cfg.csvDir / (base + "history.csv");
    std::filesystem::remove(places);
    std::filesystem::remove(history);
    if (data.ids.empty()) return;
    {
        loki::io::CsvTable t;
        t.addText("point", data.ids);
        positions(t, data.points);
        addStates(t, r.points);
        t.addText("axes", {axes});
        t.write(places);
    }
    if (r.times.empty()) return;
    loki::io::CsvTable       t;
    std::vector<std::string> ids;
    std::vector<double>      years;
    std::vector<GroundState> states;
    for (std::size_t i = 0; i < data.ids.size(); ++i) {
        ids.insert(ids.end(), r.times.size(), data.ids[i]);
        years.insert(years.end(), r.times.begin(), r.times.end());
        states.insert(states.end(), r.history[i].begin(), r.history[i].end());
    }
    t.addText("point", ids);
    t.add("year", years);
    addStates(t, states);
    t.write(history);
}

} // namespace loki::geodesy
