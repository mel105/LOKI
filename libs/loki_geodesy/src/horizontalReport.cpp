/**
 * @file horizontalReport.cpp
 * @brief Protocol and CSV files of HorizontalAnalyzer.
 */
#include <loki/geodesy/horizontalAnalyzer.hpp>

#include "networkReportTools.hpp"
#include "planEllipse.hpp"

#include <loki/core/exceptions.hpp>
#include <loki/core/logger.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <limits>
#include <numbers>

using namespace loki;
using namespace loki::geodesyreport;
using namespace loki::geodesy::networkreport;

namespace loki::geodesy {

namespace {

constexpr double NOT_A_NUMBER = std::numeric_limits<double>::quiet_NaN();

const char* typeName(PlanObservationType t)
{
    switch (t) {
        case PlanObservationType::DISTANCE:  return "distance";
        case PlanObservationType::DIRECTION: return "direction";
        case PlanObservationType::ANGLE:     return "angle";
        case PlanObservationType::BEARING:   return "bearing";
        case PlanObservationType::VECTOR:    break;
    }
    return "vector";
}

bool isLength(PlanObservationType t)
{
    return t == PlanObservationType::DISTANCE || t == PlanObservationType::VECTOR;
}

Eigen::Matrix2d covarianceOf(const HorizontalEstimate& e, std::size_t p)
{
    const auto i = static_cast<Eigen::Index>(2 * p);
    return e.covariance.block<2, 2>(i, i);
}

PlanEllipse ellipseOf(const HorizontalEstimate& e, std::size_t p, double confidence)
{
    return planEllipse(covarianceOf(e, p), confidence);
}

/// Names, values and accuracies of the measurements for the tables.
struct Measurements {
    std::vector<MeasurementText> texts;
    std::vector<Eigen::Vector2d> values;
    std::vector<Eigen::Vector2d> sigmas;
};

Measurements measurementsOf(const HorizontalData& data, const HorizontalEstimate& e,
                            const std::array<std::string, 2>& axis)
{
    Measurements out;
    for (std::size_t i = 0; i < data.observations.size(); ++i) {
        const PlanObservation& o = data.observations[i];
        const PlanResidual&    r = e.observations[i];
        out.texts.push_back({typeName(o.type), data.points[o.station].id, data.points[o.target].id,
                             o.type == PlanObservationType::ANGLE ? data.points[o.secondTarget].id : "",
                             isLength(o.type), {axis[0], axis[1]},
                             r.influence > 0.0 ? data.points[r.influencePoint].id : "-"});
        out.values.push_back(o.value);
        out.sigmas.push_back(o.covariance.diagonal().cwiseSqrt());
    }
    return out;
}

std::array<std::string, 2> axisNames(const NetworkConfig& c)
{
    if (c.planeAxes == "yx") return {"Y", "X"};
    return {"E", "N"};
}

UnknownCoordinates unknownOf(const HorizontalData& data, const HorizontalEstimate& e,
                             const std::array<std::string, 2>& axis)
{
    std::vector<std::string> ids;
    for (const PlanPoint& p : data.points) ids.push_back(p.id);
    return unknownCoordinates<2>(ids, e.covariance, axis);
}

} // namespace

// -----------------------------------------------------------------------------
//  Protocol
// -----------------------------------------------------------------------------

void HorizontalAnalyzer::_writeProtocol(const HorizontalData& data, const HorizontalEstimate& e,
                                        const std::string& dataset) const
{
    std::filesystem::create_directories(m_cfg.protocolsDir);
    const std::filesystem::path path = m_cfg.protocolsDir / ("network_" + dataset + "_protocol.txt");
    std::ofstream f(path);
    if (!f.is_open()) throw IoException("HorizontalAnalyzer: cannot write " + path.string());

    const NetworkConfig&           c     = m_cfg.network;
    const HorizontalNetworkConfig& h     = c.horizontal;
    const bool                     free  = h.datum == "free";
    const bool                     isPlan = c.isPlan();
    const bool                     south = c.planeAxes == "yx";
    const std::array<std::string, 2> axis = axisNames(c);
    const AngleUnit                unit  = angleUnit(h.angleUnit);
    const std::string              rule(120, '=');
    const std::string              line(118, '-');
    const auto cell  = [&f](int width, const std::string& text) { f << std::setw(width) << text; };
    const auto count = [&](PlanPointRole role) {
        return std::count_if(data.points.begin(), data.points.end(),
                             [role](const PlanPoint& p) { return p.role == role; });
    };
    const auto ofType = [&](PlanObservationType t) {
        return std::count_if(data.observations.begin(), data.observations.end(),
                             [t](const PlanObservation& o) { return o.type == t; });
    };
    const auto left = std::count_if(e.observations.begin(), e.observations.end(),
                                    [](const PlanResidual& r) { return !r.used; });

    f << std::left << rule << "\n  LOKI NETWORK PROTOCOL: "
      << (isPlan ? "PLAN OF A HORIZONTAL NETWORK" : "HORIZONTAL NETWORK") << "\n" << rule << "\n"
      << "  Points           : " << c.points.file << "\n"
      << "  Measurements     : " << c.observations.file << ", " << data.observations.size()
      << (isPlan ? "" : ", left out " + std::to_string(left)) << "\n                     "
      << ofType(PlanObservationType::DISTANCE) << " distances, "
      << ofType(PlanObservationType::DIRECTION) << " directions, "
      << ofType(PlanObservationType::ANGLE) << " angles, "
      << ofType(PlanObservationType::BEARING) << " bearings, "
      << ofType(PlanObservationType::VECTOR) << " vectors\n";
    if (free) {
        f << "  Datum            : free network, the nearest one to the given coordinates of all "
          << data.points.size() << " points\n"
          << "  Not measured     : " << e.defect
          << " of 4 (two shifts, rotation, scale) are only from the given coordinates\n";
    } else {
        f << "  Known points     : " << count(PlanPointRole::FIXED) << " fixed, "
          << count(PlanPointRole::WEIGHTED) << " with an accuracy\n"
          << "  New points       : " << count(PlanPointRole::NEW) << "\n";
    }
    writeSummary(f, e, c, h.estimateScale, "distance in the plane");
    if (!data.unused.empty()) {
        f << "  Not used         : " << data.unused.size() << " point(s) without measurements\n";
    }

    f << (isPlan ? "\nEXPECTED ACCURACY OF THE COORDINATES\n" : "\nADJUSTED COORDINATES\n")
      << "  Ellipse: contains the point with a probability of " << fixed(100.0 * h.confidenceLevel, 1)
      << " %, azimuth of its longer axis from the " << (south ? "X" : "N") << " axis.\n\n  ";
    cell(14, "point"); cell(17, axis[0] + " [m]"); cell(17, axis[1] + " [m]");
    cell(10, "s" + axis[0] + " [mm]"); cell(10, "s" + axis[1] + " [mm]");
    cell(10, "a [mm]"); cell(10, "b [mm]"); cell(12, "az. [" + unit.name + "]");
    f << "note\n  " << line << "\n";
    for (std::size_t p = 0; p < data.points.size(); ++p) {
        const Eigen::Matrix2d q     = covarianceOf(e, p);
        const PlanEllipse     s     = ellipseOf(e, p, h.confidenceLevel);
        const PlanPoint&      point = data.points[p];
        f << "  ";
        cell(14, point.id + " ");
        cell(17, fixed(e.positions[p].x(), M_DECIMALS));
        cell(17, fixed(e.positions[p].y(), M_DECIMALS));
        if (q.trace() > 0.0) {
            cell(10, mm(std::sqrt(q(0, 0)))); cell(10, mm(std::sqrt(q(1, 1))));
            cell(10, mm(s.a)); cell(10, mm(s.b)); cell(12, fixed(s.azimuthRad * unit.perRadian, 1));
        } else {
            for (const int width : {10, 10, 10, 10, 12}) cell(width, "-");
        }
        if (isPlan) {
            f << roleName(point.role, free);
        } else if (free) {
            const Eigen::Vector2d d = e.positions[p] - e.approximate[p];
            if (point.position) f << "shift " << mm(d.x()) << ", " << mm(d.y()) << " mm";
        } else if (e.known[p]) {
            const PlanResidual& r = *e.known[p];
            f << "corr. " << mm(r.correction.x()) << ", " << mm(r.correction.y()) << " mm, "
              << verdictWithGroup(r);
        } else if (point.role == PlanPointRole::FIXED) {
            f << "fixed";
        }
        f << "\n";
    }

    const Measurements m = measurementsOf(data, e, axis);
    if (isPlan) {
        writePlanTable<2>(f, m.texts, m.values, m.sigmas, e.observations, unit, c.significance, h.power);
    } else {
        writeMeasurementTable<2>(f, m.texts, m.values, e.observations, unit, c.significance, h.power);
        writeOrientations(f, data.sets, e, unit);
    }
    writeCovariance(f, unknownOf(data, e, axis), e.covariance, "network_" + dataset + "_covariance.csv");
    f << "\n" << rule << "\n";
    LOKI_INFO("HorizontalAnalyzer: protocol written to " + path.string());
}

// -----------------------------------------------------------------------------
//  CSV
// -----------------------------------------------------------------------------

void HorizontalAnalyzer::_writeCsv(const HorizontalData& data, const HorizontalEstimate& e,
                                   const std::string& dataset) const
{
    const NetworkConfig&           c    = m_cfg.network;
    const HorizontalNetworkConfig& h    = c.horizontal;
    const bool                     free = h.datum == "free";
    const std::string              base = "network_" + dataset + "_";
    {
        std::vector<std::string> id, role, test;
        for (std::size_t p = 0; p < data.points.size(); ++p) {
            id.push_back(data.points[p].id);
            role.emplace_back(roleName(data.points[p].role, free));
            test.emplace_back(e.known[p] && !c.isPlan() ? verdict(*e.known[p]) : "-");
        }
        loki::io::CsvTable t;
        t.addText("point", id);
        t.addText("role", role);
        const auto add = [&](const std::string& name, auto value) {
            std::vector<double> column;
            for (std::size_t p = 0; p < data.points.size(); ++p) column.push_back(value(p));
            t.add(name, column);
        };
        add("x_m", [&](std::size_t p) { return e.positions[p].x(); });
        add("y_m", [&](std::size_t p) { return e.positions[p].y(); });
        add("sigma_x_m", [&](std::size_t p) { return std::sqrt(covarianceOf(e, p)(0, 0)); });
        add("sigma_y_m", [&](std::size_t p) { return std::sqrt(covarianceOf(e, p)(1, 1)); });
        add("ellipse_a_m", [&](std::size_t p) { return ellipseOf(e, p, h.confidenceLevel).a; });
        add("ellipse_b_m", [&](std::size_t p) { return ellipseOf(e, p, h.confidenceLevel).b; });
        add("ellipse_azimuth_deg", [&](std::size_t p) {
            return ellipseOf(e, p, h.confidenceLevel).azimuthRad * 180.0 / std::numbers::pi;
        });
        for (Eigen::Index k = 0; k < 2; ++k) {
            // Correction of a known point, shift of a free one from its given coordinates.
            add(k == 0 ? "correction_x_m" : "correction_y_m", [&](std::size_t p) {
                if (e.known[p]) return e.known[p]->correction(k);
                return free && data.points[p].position ? (e.positions[p] - e.approximate[p])(k)
                                                       : NOT_A_NUMBER;
            });
        }
        add("p_value", [&](std::size_t p) { return e.known[p] ? e.known[p]->pValue : NOT_A_NUMBER; });
        t.addText("test", test);
        t.add("confidence", h.confidenceLevel);
        t.addText("axes", {c.planeAxes});
        t.addText("task", {c.task});
        t.addText("datum", {h.datum});
        t.add("sigma0", c.isPlan() ? NOT_A_NUMBER : e.sigma0);
        t.add("redundancy", static_cast<double>(e.dof));
        t.addText("variance", {c.isPlan() ? "a_priori" : c.variance});
        t.write(m_cfg.csvDir / (base + "positions.csv"));
    }
    const std::array<std::string, 2> axis = axisNames(c);
    const Measurements               m    = measurementsOf(data, e, axis);
    writeMeasurementCsv<2>(m_cfg.csvDir / (base + "measurements.csv"), m.texts, m.values, m.sigmas,
                           e.observations, angleUnit(h.angleUnit), c.significance, h.power,
                           c.isPlan());
    writeCovarianceCsv(m_cfg.csvDir / (base + "covariance.csv"), unknownOf(data, e, axis), e.covariance);
}

} // namespace loki::geodesy
