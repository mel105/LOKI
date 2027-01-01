/**
 * @file plateReport.cpp
 * @brief Protocol and CSV files of PlateAnalyzer.
 */
#include <loki/geodesy/plateAnalyzer.hpp>

#include "planEllipse.hpp"
#include "reportFormat.hpp"

#include <loki/core/exceptions.hpp>
#include <loki/core/logger.hpp>
#include <loki/io/csvTable.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iomanip>
#include <limits>
#include <numbers>
#include <utility>

using namespace loki;
using namespace loki::geodesyreport;

namespace loki::geodesy {

namespace {

constexpr double TO_DEG = 180.0 / std::numbers::pi;
const char*      FRAME  = "frame";      ///< A rotation that is not relative to another plate.

const char* fitName(PlateFit f)
{
    switch (f) {
        case PlateFit::GOOD:       return "moves with the plate";
        case PlateFit::DIFFERENT:  return "MOVES DIFFERENTLY";
        case PlateFit::REMOVED:    return "MOVES DIFFERENTLY, left out";
        case PlateFit::EXCLUDED:   return "left out by you";
        case PlateFit::UNCHECKED:  return "nothing checks it";
        case PlateFit::MODEL_ONLY: break;
    }
    return "computed";
}

/// Small differences without a minus at zero.
std::string mm(double v) { return fixed(std::abs(v) < 0.005 ? 0.0 : v, 2); }

/// Rotations of the plates, then of every plate relative to those before it.
struct NamedRotation {
    std::string   plate;
    std::string   fixed;
    PlateRotation rotation;
};

std::vector<NamedRotation> rotations(const PlateData& data, const PlateMotion& m)
{
    std::vector<NamedRotation> out;
    for (std::size_t p = 0; p < data.plates.size(); ++p) out.push_back({data.plates[p], FRAME, m.plates[p]});
    for (std::size_t i = 0; i < data.plates.size(); ++i) {
        for (std::size_t k = i + 1; k < data.plates.size(); ++k) {
            out.push_back({data.plates[k], data.plates[i], relativeRotation(m, k, i)});
        }
    }
    return out;
}

} // namespace

void PlateAnalyzer::_writeProtocol(const PlateData& data, const PlateMotion& m) const
{
    std::filesystem::create_directories(m_cfg.protocolsDir);
    const std::filesystem::path path = m_cfg.protocolsDir / ("deformation_" + data.dataset + "_protocol.txt");
    std::ofstream               f(path);
    if (!f.is_open()) throw IoException("PlateAnalyzer: cannot write " + path.string());

    const DeformationConfig&         c     = m_cfg.deformation;
    const std::vector<NamedRotation> all   = rotations(data, m);
    const std::string                rule(120, '=');
    const std::string                line(118, '-');
    const auto cell  = [&f](int width, const std::string& text) { f << std::setw(width) << text; };
    const auto count = [&](PlateFit fit) {
        return std::count_if(m.stations.begin(), m.stations.end(),
                             [fit](const PlateVelocity& v) { return v.fit == fit; });
    };
    std::size_t used = 0;
    for (const std::size_t n : m.used) used += n;

    f << std::left << rule << "\n  LOKI DEFORMATION PROTOCOL -- TECTONIC PLATES\n" << rule << "\n"
      << "  Stations             : " << c.plate.file << "\n"
      << "  Plates               : " << data.plates.size() << "\n"
      << "  Used stations        : " << used << " of " << data.stations.size() << "\n"
      << "  Move differently     : " << count(PlateFit::DIFFERENT) + count(PlateFit::REMOVED)
      << " (test level " << c.significance << ", about " << fixed(c.significance * static_cast<double>(used), 1)
      << " of them by chance)\n";
    if (!m.removed.empty()) {
        f << "  Left out, in order   :";
        for (const std::size_t i : m.removed) f << " " << data.stations[i].name;
        f << "\n";
    }
    if (c.plate.addedSigmaMm > 0.0) {
        f << "  Added error          : " << fixed(c.plate.addedSigmaMm, 3) << " mm/yr to every velocity\n";
    }
    f << "  Redundancy           : " << m.dof << "\n"
      << "  sigma0               : " << fixed(m.sigma0, 3)
      << (m.dof == 0 ? ""
                     : ", 1 = the differences agree with the accuracy of the velocities, p-value "
                           + fixed(m.pValue, 5)) << "\n"
      << "  Accuracy below       : "
      << (m.scaled ? "from the fit (multiplied by sigma0, F tests)"
                   : "from the accuracy of the velocities (chi-square tests)") << "\n";
    if (m.scaled && m.pValue < c.significance && m.sigma0 > 1.0) {
        f << "  The velocities agree worse than their accuracy says. Either it is too optimistic, which is\n"
          << "  usual for GNSS solutions, or the area is not rigid.\n";
    }

    const auto table = [&](bool relative) {
        f << "  ";
        cell(16, "plate"); if (relative) cell(16, "relative to");
        cell(12, "lat. [deg]"); cell(12, "lon. [deg]"); cell(13, "rate [/Myr]"); cell(9, "+-");
        cell(9, "a [deg]"); cell(9, "b [deg]"); cell(12, "az. [deg]");
        f << (relative ? "p-value" : "stations") << "\n  " << line << "\n";
        for (std::size_t i = 0; i < all.size(); ++i) {
            if ((all[i].fixed == FRAME && i < data.plates.size()) == relative) continue;
            const EulerPole&  p = all[i].rotation.pole;
            const PlanEllipse e = planEllipse(p.covariance, c.confidenceLevel);
            f << "  ";
            cell(16, all[i].plate + " ");
            if (relative) cell(16, all[i].fixed + " ");
            cell(12, fixed(p.latDeg, 3)); cell(12, fixed(p.lonDeg, 3)); cell(13, fixed(p.rate, 4));
            cell(9, fixed(p.sigmaRate, 4)); cell(9, fixed(e.a, 3)); cell(9, fixed(e.b, 3));
            cell(12, fixed(e.azimuthRad * TO_DEG, 1));
            if (!relative) f << m.used[i] << "\n";
            else f << fixed(all[i].rotation.pValue, 5)
                   << (all[i].rotation.pValue < c.significance ? "" : "  not two different plates") << "\n";
        }
    };
    f << "\nEULER POLES\n"
      << "  The plate turns about the pole counterclockwise, seen from above, by the rate in degrees per\n"
      << "  million years. The latitude is geocentric. a, b, az.: ellipse of errors of the pole, "
      << fixed(100.0 * c.confidenceLevel, 1) << " %.\n\n";
    table(false);

    f << "\nROTATION ABOUT THE AXES OF THE EARTH [mas/yr]\n\n  ";
    cell(16, "plate"); cell(11, "X"); cell(10, "+-"); cell(11, "Y"); cell(10, "+-"); cell(11, "Z");
    cell(10, "+-"); cell(9, "rho XY"); cell(9, "rho XZ");
    f << "rho YZ\n  " << line << "\n";
    for (std::size_t p = 0; p < data.plates.size(); ++p) {
        const PlateRotation&  r = m.plates[p];
        const Eigen::Vector3d s = r.covariance.diagonal().cwiseSqrt();
        f << "  ";
        cell(16, data.plates[p] + " ");
        for (Eigen::Index i = 0; i < 3; ++i) { cell(11, fixed(r.omega(i), 4)); cell(10, fixed(s(i), 4)); }
        cell(9, fixed(r.covariance(0, 1) / (s(0) * s(1)), 3));
        cell(9, fixed(r.covariance(0, 2) / (s(0) * s(2)), 3));
        f << fixed(r.covariance(1, 2) / (s(1) * s(2)), 3) << "\n";
    }

    if (c.plate.originRate) {
        f << "\nVELOCITY OF THE ORIGIN OF THE FRAME [mm/yr], common to all plates\n";
        const std::array<const char*, 3> axes{"X", "Y", "Z"};
        for (Eigen::Index i = 0; i < 3; ++i) {
            f << "  " << axes[static_cast<std::size_t>(i)] << "  " << fixed(m.originRate(i), 3) << "  +- "
              << fixed(std::sqrt(m.originCovariance(i, i)), 3) << "\n";
        }
    }

    if (data.plates.size() > 1) {
        f << "\nPLATES RELATIVE TO EACH OTHER\n"
          << "  p-value: chance of such a difference if both were one plate.\n\n";
        table(true);
    }

    f << "\nSTATIONS, VELOCITIES TO THE EAST AND NORTH [mm/yr]\n"
      << "  +- E, +- N: accuracy of the model. Difference = given velocity minus the model.\n"
      << "  p-value: chance of such a difference for a station that moves with the plate.\n\n  ";
    cell(12, "station"); cell(16, "plate"); cell(9, "vE"); cell(9, "vN"); cell(10, "model E"); cell(10, "model N");
    cell(8, "+- E"); cell(8, "+- N"); cell(8, "dE"); cell(8, "dN"); cell(10, "p-value");
    f << "result\n  " << line << "\n";
    for (std::size_t i = 0; i < data.stations.size(); ++i) {
        const PlateStation&  s = data.stations[i];
        const PlateVelocity& v = m.stations[i];
        f << "  ";
        cell(12, s.name + " "); cell(16, data.plates[s.plate] + " ");
        cell(9, s.velocity ? mm(s.velocity->x()) : "-"); cell(9, s.velocity ? mm(s.velocity->y()) : "-");
        cell(10, mm(v.model.x())); cell(10, mm(v.model.y()));
        cell(8, fixed(std::sqrt(v.modelCovariance(0, 0)), 2)); cell(8, fixed(std::sqrt(v.modelCovariance(1, 1)), 2));
        cell(8, mm(v.residual.x())); cell(8, mm(v.residual.y())); cell(10, fixed(v.pValue, 5));
        f << fitName(v.fit) << "\n";
    }
    f << "\n" << rule << "\n";
    LOKI_INFO("PlateAnalyzer: protocol written to " + path.string());
}

void PlateAnalyzer::_writeCsv(const PlateData& data, const PlateMotion& m) const
{
    const DeformationConfig& c    = m_cfg.deformation;
    const std::string        base = "deformation_" + data.dataset + "_";
    {
        loki::io::CsvTable       t;
        std::vector<std::string> names, plates, results;
        for (std::size_t i = 0; i < data.stations.size(); ++i) {
            names.push_back(data.stations[i].name);
            plates.push_back(data.plates[data.stations[i].plate]);
            results.emplace_back(fitName(m.stations[i].fit));
        }
        t.addText("station", names);
        t.addText("plate", plates);
        t.addText("result", results);
        const auto add = [&](const std::string& name, const std::function<double(std::size_t)>& value) {
            std::vector<double> column;
            for (std::size_t i = 0; i < data.stations.size(); ++i) column.push_back(value(i));
            t.add(name, column);
        };
        const auto given = [&](Eigen::Index k) {
            return [&, k](std::size_t i) {
                const auto& v = data.stations[i].velocity;
                return v ? (*v)(k) : std::numeric_limits<double>::quiet_NaN();
            };
        };
        const auto ellipse = [&](std::size_t i) {
            // NaN for a station without a velocity.
            return planEllipse(m.stations[i].residualCovariance, c.confidenceLevel);
        };
        add("latitude_deg", [&](std::size_t i) { return data.stations[i].latDeg; });
        add("longitude_deg", [&](std::size_t i) { return data.stations[i].lonDeg; });
        add("velocity_e_mm", given(0));
        add("velocity_n_mm", given(1));
        add("model_e_mm", [&](std::size_t i) { return m.stations[i].model.x(); });
        add("model_n_mm", [&](std::size_t i) { return m.stations[i].model.y(); });
        add("sigma_model_e_mm", [&](std::size_t i) { return std::sqrt(m.stations[i].modelCovariance(0, 0)); });
        add("sigma_model_n_mm", [&](std::size_t i) { return std::sqrt(m.stations[i].modelCovariance(1, 1)); });
        add("difference_e_mm", [&](std::size_t i) { return m.stations[i].residual.x(); });
        add("difference_n_mm", [&](std::size_t i) { return m.stations[i].residual.y(); });
        add("ellipse_a_mm", [&](std::size_t i) { return ellipse(i).a; });
        add("ellipse_b_mm", [&](std::size_t i) { return ellipse(i).b; });
        add("ellipse_azimuth_deg", [&](std::size_t i) { return ellipse(i).azimuthRad * TO_DEG; });
        add("p_value", [&](std::size_t i) { return m.stations[i].pValue; });
        t.add("confidence", c.confidenceLevel);
        t.add("significance", c.significance);
        t.add("sigma0", m.sigma0);
        t.write(m_cfg.csvDir / (base + "stations.csv"));
    }

    const std::vector<NamedRotation> all = rotations(data, m);
    loki::io::CsvTable               t;
    std::vector<std::string>         plates, fixedPlates;
    for (const NamedRotation& r : all) {
        plates.push_back(r.plate);
        fixedPlates.push_back(r.fixed);
    }
    t.addText("plate", plates);
    t.addText("relative_to", fixedPlates);
    const auto add = [&](const std::string& name, const std::function<double(const PlateRotation&)>& value) {
        std::vector<double> column;
        for (const NamedRotation& r : all) column.push_back(value(r.rotation));
        t.add(name, column);
    };
    const auto ellipse = [&](const PlateRotation& r) { return planEllipse(r.pole.covariance, c.confidenceLevel); };
    add("latitude_deg", [](const PlateRotation& r) { return r.pole.latDeg; });
    add("longitude_deg", [](const PlateRotation& r) { return r.pole.lonDeg; });
    add("rate_deg_myr", [](const PlateRotation& r) { return r.pole.rate; });
    add("sigma_rate_deg_myr", [](const PlateRotation& r) { return r.pole.sigmaRate; });
    add("ellipse_a_deg", [&](const PlateRotation& r) { return ellipse(r).a; });
    add("ellipse_b_deg", [&](const PlateRotation& r) { return ellipse(r).b; });
    add("ellipse_azimuth_deg", [&](const PlateRotation& r) { return ellipse(r).azimuthRad * TO_DEG; });
    const std::array<std::string, 3> axes{"x", "y", "z"};
    for (Eigen::Index i = 0; i < 3; ++i) {
        const std::string name = "omega_" + axes[static_cast<std::size_t>(i)] + "_mas_yr";
        add(name, [i](const PlateRotation& r) { return r.omega(i); });
        add("sigma_" + name, [i](const PlateRotation& r) { return std::sqrt(r.covariance(i, i)); });
    }
    for (const auto& [i, k] : {std::pair<Eigen::Index, Eigen::Index>{0, 1}, {0, 2}, {1, 2}}) {
        add("covariance_" + axes[static_cast<std::size_t>(i)] + axes[static_cast<std::size_t>(k)],
            [i = i, k = k](const PlateRotation& r) { return r.covariance(i, k); });
    }
    add("p_value", [](const PlateRotation& r) { return r.pValue; });
    t.add("confidence", c.confidenceLevel);
    t.write(m_cfg.csvDir / (base + "poles.csv"));
}

} // namespace loki::geodesy
