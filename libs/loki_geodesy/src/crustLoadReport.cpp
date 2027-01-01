/**
 * @file crustLoadReport.cpp
 * @brief Protocol and CSV files of CrustLoadAnalyzer.
 */
#include <loki/geodesy/crustLoadAnalyzer.hpp>

#include "reportFormat.hpp"

#include <loki/core/exceptions.hpp>
#include <loki/core/logger.hpp>
#include <loki/io/csvTable.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iomanip>

using namespace loki;
using namespace loki::geodesyreport;

namespace loki::geodesy {

namespace {

constexpr double TO_MM       = 1000.0;
constexpr double TO_KM       = 1.0e-3;
constexpr double TO_GPA      = 1.0e-9;
constexpr double TO_MT       = 1.0e-9;      // kg to millions of tonnes
constexpr double TO_KM2      = 1.0e-6;
constexpr int    MM_DECIMALS = 3;

std::string mm(double metres) { return fixed(metres * TO_MM + 0.0, MM_DECIMALS); }

} // namespace

void CrustLoadAnalyzer::_writeProtocol(const CrustLoadData& data, const CrustLoadResult& r) const
{
    std::filesystem::create_directories(m_cfg.protocolsDir);
    const std::filesystem::path path = m_cfg.protocolsDir / ("deformation_" + data.dataset + "_protocol.txt");
    std::ofstream               f(path);
    if (!f.is_open()) throw IoException("CrustLoadAnalyzer: cannot write " + path.string());

    const DeformationConfig& c        = m_cfg.deformation;
    const bool               south    = c.planeAxes == "yx" && !data.geodetic;
    const int                decimals = data.geodetic ? 7 : 2;
    const std::string        rule(110, '=');
    const std::string        line(108, '-');
    const auto cell = [&f](int width, const std::string& text) { f << std::setw(width) << text; };
    // Coordinates in the order of the input files.
    const auto place = [&](const Eigen::Vector2d& p) {
        return std::array<std::string, 2>{fixed(data.geodetic ? p.y() : p.x(), decimals),
                                          fixed(data.geodetic ? p.x() : p.y(), decimals)};
    };
    const std::string first  = data.geodetic ? "lat [deg]" : south ? "Y [m]" : "E [m]";
    const std::string second = data.geodetic ? "lon [deg]" : south ? "X [m]" : "N [m]";

    f << std::left << rule << "\n  LOKI DEFORMATION PROTOCOL -- LOAD OF THE EARTH CRUST\n" << rule << "\n"
      << "  Loads            : " << c.load.file << "\n"
      << "  Points           : " << (c.load.pointsFile.empty() ? "none, only the map" : c.load.pointsFile) << "\n"
      << "  Earth            : PREM" << (c.load.crustFile.empty() ? ", continental crust"
                                                                 : " with the upper layers " + c.load.crustFile)
      << "\n  Total mass       : " << fixed(r.mass * TO_MT + 0.0, 4) << " million tonnes\n";

    f << "\nLOADS\n\n  ";
    cell(24, "name"); cell(14, "area [km2]"); cell(20, "mass on 1 m2 [kg]");
    f << "mass [million t]\n  " << line << "\n";
    for (std::size_t i = 0; i < data.loads.size(); ++i) {
        f << "  ";
        cell(24, data.loads[i].name + " ");
        cell(14, fixed(r.areas[i] * TO_KM2, 4));
        cell(20, fixed(data.loads[i].surfaceMass, 1));
        f << fixed(r.areas[i] * data.loads[i].surfaceMass * TO_MT + 0.0, 4) << "\n";
    }

    f << "\nMOVEMENT OF THE SURFACE\n"
      << "  This is the elastic movement, which comes at once with the load and goes away with it. Slow\n"
      << "  settlement of soil and water in the pores are not included. Largest values are from the map.\n\n";
    const auto byHeight = [](const Eigen::Vector3d& a, const Eigen::Vector3d& b) { return a.z() < b.z(); };
    const auto lowest   = std::min_element(r.mapMovements.begin(), r.mapMovements.end(), byHeight);
    const auto highest  = std::max_element(r.mapMovements.begin(), r.mapMovements.end(), byHeight);
    const auto side     = std::max_element(r.mapMovements.begin(), r.mapMovements.end(),
        [](const Eigen::Vector3d& a, const Eigen::Vector3d& b) {
            return a.head<2>().norm() < b.head<2>().norm();
        });
    const auto extreme = [&](const char* title, auto it, double value) {
        const auto p = place(r.map[static_cast<std::size_t>(it - r.mapMovements.begin())]);
        f << "  " << std::setw(26) << title << ": " << mm(value) << " mm at " << p[0] << ", " << p[1] << "\n";
    };
    if (lowest->z() < 0.0) extreme("Largest subsidence", lowest, -lowest->z());
    if (highest->z() > 0.0) extreme("Largest uplift", highest, highest->z());
    extreme("Largest horizontal", side, side->head<2>().norm());
    if (!data.ids.empty()) {
        f << "\n  ";
        cell(16, "point"); cell(16, first); cell(16, second); cell(12, "up [mm]");
        cell(12, south ? "dY [mm]" : "east [mm]"); cell(12, south ? "dX [mm]" : "north [mm]");
        f << "horizontal [mm]\n  " << line << "\n";
        for (std::size_t i = 0; i < data.ids.size(); ++i) {
            const Eigen::Vector3d& m = r.movements[i];
            const auto             p = place(data.points[i]);
            f << "  ";
            cell(16, data.ids[i] + " "); cell(16, p[0]); cell(16, p[1]); cell(12, mm(m.z()));
            cell(12, mm(m.x())); cell(12, mm(m.y()));
            f << mm(m.head<2>().norm()) << "\n";
        }
    }

    f << "\nUPPER LAYERS OF THE EARTH\n\n  ";
    cell(18, "depth [km]"); cell(18, "density [kg/m3]"); cell(12, "vp [km/s]"); cell(12, "vs [km/s]");
    cell(26, "Young's modulus [GPa]");
    f << "Poisson's ratio\n  " << line << "\n";
    constexpr double SHOWN = 30.0e3;        // depth [m]
    const auto&      layers = data.earth.layers();
    for (std::size_t i = layers.size(); i-- > 0 && data.earth.radius() - layers[i].top < SHOWN;) {
        const EarthProperties p = data.earth.at(i, layers[i].top);
        const double          nu = 0.5 * p.lambda / (p.lambda + p.mu);
        f << "  ";
        cell(18, fixed((data.earth.radius() - layers[i].top) * TO_KM, 2) + " - "
                     + fixed((data.earth.radius() - data.earth.bottom(i)) * TO_KM, 2));
        cell(18, fixed(p.density, 0));
        cell(12, fixed(std::sqrt((p.lambda + 2.0 * p.mu) / p.density) * TO_KM, 2));
        cell(12, fixed(std::sqrt(p.mu / p.density) * TO_KM, 2));
        cell(26, fixed(2.0 * p.mu * (1.0 + nu) * TO_GPA, 1));
        f << fixed(nu, 3) << "\n";
    }
    f << "\n  Close to a small load the result depends mainly on Young's modulus of the uppermost layer.\n"
      << "  In rock two times softer the movement is about two times larger. Own layers can be given in\n"
      << "  deformation.load.crust_file.\n\n" << rule << "\n";
    LOKI_INFO("CrustLoadAnalyzer: protocol written to " + path.string());
}

void CrustLoadAnalyzer::_writeCsv(const CrustLoadData& data, const CrustLoadResult& r) const
{
    const std::string base = "deformation_" + data.dataset + "_";
    const std::string axes = data.geodetic ? "geodetic" : m_cfg.deformation.planeAxes;
    const auto        add  = [](loki::io::CsvTable& t, const std::string& name, const auto& items, auto value) {
        std::vector<double> column;
        for (const auto& item : items) column.push_back(value(item));
        t.add(name, column);
    };
    const auto positions = [&](loki::io::CsvTable& t, const std::vector<Eigen::Vector2d>& p) {
        add(t, data.geodetic ? "lon_deg" : "x_m", p, [](const Eigen::Vector2d& v) { return v.x(); });
        add(t, data.geodetic ? "lat_deg" : "y_m", p, [](const Eigen::Vector2d& v) { return v.y(); });
    };
    const auto movements = [&](loki::io::CsvTable& t, const std::vector<Eigen::Vector3d>& m) {
        add(t, "up_m", m, [](const Eigen::Vector3d& v) { return v.z(); });
        add(t, "movement_x_m", m, [](const Eigen::Vector3d& v) { return v.x(); });
        add(t, "movement_y_m", m, [](const Eigen::Vector3d& v) { return v.y(); });
    };
    const std::filesystem::path sites = m_cfg.csvDir / (base + "sites.csv");
    if (data.ids.empty()) {
        std::filesystem::remove(sites);     // a table of an earlier run would not belong here
    } else {
        loki::io::CsvTable t;
        t.addText("point", data.ids);
        positions(t, data.points);
        movements(t, r.movements);
        t.addText("axes", {axes});
        t.write(sites);
    }
    {
        loki::io::CsvTable t;
        positions(t, r.map);
        movements(t, r.mapMovements);
        t.addText("axes", {axes});
        t.add("mass_kg", r.mass);
        t.write(m_cfg.csvDir / (base + "map.csv"));
    }
    {
        loki::io::CsvTable           t;
        std::vector<std::string>     names;
        std::vector<Eigen::Vector2d> vertices;
        std::vector<double>          mass;
        for (const LoadPolygon& load : data.loads) {
            for (const Eigen::Vector2d& v : load.vertices) {
                names.push_back(load.name);
                vertices.push_back(v);
                mass.push_back(load.surfaceMass);
            }
        }
        t.addText("load", names);
        positions(t, vertices);
        t.add("surface_mass_kg_m2", mass);
        t.write(m_cfg.csvDir / (base + "outline.csv"));
    }
    loki::io::CsvTable t;
    t.add("distance_m", r.distances);
    add(t, "up_m_per_kg", r.responses, [](const LoadResponse& v) { return v.vertical; });
    add(t, "away_m_per_kg", r.responses, [](const LoadResponse& v) { return v.horizontal; });
    t.write(m_cfg.csvDir / (base + "distance.csv"));
}

} // namespace loki::geodesy
