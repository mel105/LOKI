/**
 * @file horizontalReport.cpp
 * @brief Protocol and CSV files of HorizontalAnalyzer.
 */
#include <loki/geodesy/horizontalAnalyzer.hpp>

#include "reportFormat.hpp"

#include <loki/core/exceptions.hpp>
#include <loki/core/logger.hpp>
#include <loki/io/csvTable.hpp>
#include <loki/math/errorEllipse.hpp>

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

namespace loki::geodesy {

namespace {

constexpr double      TO_MM        = 1000.0;
constexpr double      PPM          = 1.0e6;
constexpr double      NOT_A_NUMBER = std::numeric_limits<double>::quiet_NaN();
constexpr int         M_DECIMALS   = 4;
constexpr int         MM_DECIMALS  = 2;
constexpr int         ANGLE_DECIMALS = 5;
constexpr std::size_t MAX_MATRIX   = 5;         // unknown points with the matrix in the protocol

std::string mm(double metres) { return fixed(metres * TO_MM + 0.0, MM_DECIMALS); }

/// Units of the angles in the files and in the output.
struct AngleUnit {
    std::string name;
    std::string smallName;
    double      perRadian;
    double      smallPerRadian;
};

AngleUnit angleUnit(const std::string& name)
{
    if (name == "gon") {
        return {"gon", "mgon", 200.0 / std::numbers::pi, 200.0e3 / std::numbers::pi};
    }
    return {"deg", "arcsec", 180.0 / std::numbers::pi, 180.0 * 3600.0 / std::numbers::pi};
}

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

const char* verdict(const PlanResidual& r)
{
    if (!r.used) return "left out";
    if (std::isnan(r.pValue) && !r.suspicious) return "cannot be tested";
    return r.suspicious ? "SUSPICIOUS" : "ok";
}

std::string verdictWithGroup(const PlanResidual& r)
{
    return verdict(r) + (r.group > 0 ? ", group " + std::to_string(r.group) : std::string());
}

Eigen::Matrix2d covarianceOf(const HorizontalEstimate& e, std::size_t p)
{
    const auto i = static_cast<Eigen::Index>(2 * p);
    return e.covariance.block<2, 2>(i, i);
}

/// Confidence ellipse; the azimuth is a bearing of the major axis in [0, 180) degrees.
struct Ellipse {
    double a{NOT_A_NUMBER};
    double b{NOT_A_NUMBER};
    double azimuthRad{NOT_A_NUMBER};
};

Ellipse ellipseOf(const HorizontalEstimate& e, std::size_t p, double confidence)
{
    const Eigen::Matrix2d c = covarianceOf(e, p);
    if (!(c.trace() > 0.0)) return {};
    const loki::math::ErrorEllipse s = loki::math::errorEllipse(0.5 * (c + c.transpose()));
    const double k = loki::math::confidenceScale(confidence, 2);
    // The angle is from the first axis, a bearing from the second one.
    double azimuth = std::fmod(0.5 * std::numbers::pi - s.angleRad, std::numbers::pi);
    if (azimuth < 0.0) azimuth += std::numbers::pi;
    return {k * s.a, k * s.b, azimuth};
}

std::string observationName(const HorizontalData& d, const PlanObservation& o)
{
    std::string out = d.points[o.station].id + " - " + d.points[o.target].id;
    if (o.type == PlanObservationType::ANGLE) out += " - " + d.points[o.secondTarget].id;
    return out;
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
    const bool                     south = c.planeAxes == "yx";
    const std::array<std::string, 2> axis = south ? std::array<std::string, 2>{"Y", "X"}
                                                  : std::array<std::string, 2>{"E", "N"};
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

    f << std::left << rule << "\n  LOKI NETWORK PROTOCOL: HORIZONTAL NETWORK\n" << rule << "\n"
      << "  Points           : " << c.points.file << "\n"
      << "  Measurements     : " << c.observations.file << ", " << data.observations.size()
      << ", left out " << left << "\n                     "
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
    f << "  Unknowns         : " << e.unknowns << ", iterations " << e.iterations << "\n"
      << "  Redundancy       : " << e.dof << "\n"
      << "  Sigma0           : " << fixed(e.sigma0, 4)
      << " (1 = the measurements fit as well as their accuracy says)\n";
    if (e.dof > 0) {
        f << "  Test of sigma0   : p-value " << fixed(e.globalPValue, 4)
          << (e.globalPValue < c.significance ? ", the given accuracy does not agree with the fit\n"
                                              : ", the given accuracy agrees with the fit\n");
    }
    f << "  Accuracy below   : " << (c.variance == "a_posteriori" && e.dof > 0
                                         ? "multiplied by sigma0 (a posteriori)"
                                         : "from the given accuracy (a priori)") << "\n";
    if (h.estimateScale) {
        f << "  Scale of distances: " << fixed(e.scale * PPM, 3) << " ppm, sigma "
          << fixed(e.sigmaScale * PPM, 3) << " ppm (measured = (1 + scale) * distance in the plane)\n";
    }
    if (!data.unused.empty()) {
        f << "  Not used         : " << data.unused.size() << " point(s) without measurements\n";
    }

    f << "\nADJUSTED COORDINATES\n"
      << "  Ellipse: contains the point with a probability of " << fixed(100.0 * h.confidenceLevel, 1)
      << " %, azimuth of its longer axis from the " << (south ? "X" : "N") << " axis.\n\n  ";
    cell(14, "point"); cell(17, axis[0] + " [m]"); cell(17, axis[1] + " [m]");
    cell(10, "s" + axis[0] + " [mm]"); cell(10, "s" + axis[1] + " [mm]");
    cell(10, "a [mm]"); cell(10, "b [mm]"); cell(12, "az. [" + unit.name + "]");
    f << "note\n  " << line << "\n";
    for (std::size_t p = 0; p < data.points.size(); ++p) {
        const Eigen::Matrix2d q     = covarianceOf(e, p);
        const Ellipse         s     = ellipseOf(e, p, h.confidenceLevel);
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
        if (free) {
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

    f << "\nMEASUREMENTS\n"
      << "  Values in m and " << unit.name << ", corrections (adjusted minus measured) and errors in mm and "
      << unit.smallName << ".\n"
      << "  Redund.: share of an error of the measurement that its correction shows, 0 - 1.\n"
      << "  p-value: chance of such a correction without a gross error, test level " << c.significance
      << ".\n"
      << "  Detect.: smallest error that the test finds with a probability of "
      << fixed(100.0 * h.power, 0) << " %. Influence: how far such an error\n"
      << "  moves the most sensitive point [mm]. Error: estimate if only this measurement is wrong.\n\n  ";
    cell(5, "no."); cell(11, "type"); cell(24, "points"); cell(16, "measured"); cell(10, "corr.");
    cell(10, "sigma"); cell(8, "redund."); cell(9, "p-value"); cell(9, "detect."); cell(10, "influence");
    f << "test\n  " << line << "\n";
    for (std::size_t i = 0; i < data.observations.size(); ++i) {
        const PlanObservation& o       = data.observations[i];
        const PlanResidual&    r       = e.observations[i];
        const bool             lengths = isLength(o.type);
        const double           big     = lengths ? 1.0 : unit.perRadian;
        const double           small   = lengths ? TO_MM : unit.smallPerRadian;
        for (int k = 0; k < r.dimension; ++k) {
            f << "  ";
            cell(5, k == 0 ? std::to_string(i + 1) : "");
            cell(11, typeName(o.type) + (r.dimension == 2 ? " " + axis[static_cast<std::size_t>(k)] : ""));
            cell(24, k == 0 ? observationName(data, o) + " " : "");
            cell(16, fixed(o.value(k) * big, lengths ? M_DECIMALS : ANGLE_DECIMALS));
            cell(10, fixed(r.correction(k) * small + 0.0, MM_DECIMALS));
            cell(10, fixed(r.sigmaAdjusted(k) * small, MM_DECIMALS));
            if (k == 0) {
                cell(8, r.used ? fixed(r.redundancy, 2) : "-");
                cell(9, r.used ? fixed(r.pValue, 5) : "-");
                cell(9, fixed(r.detectable * small, 1));
                cell(10, fixed(r.influence * TO_MM, 1));
                f << verdictWithGroup(r);
                if (r.suspicious || !r.used) {
                    f << ", error " << fixed(r.grossError.x() * small, MM_DECIMALS);
                    if (r.dimension == 2) f << ", " << fixed(r.grossError.y() * small, MM_DECIMALS);
                }
            }
            f << "\n";
        }
    }
    const bool groups = std::any_of(e.observations.begin(), e.observations.end(),
                                    [](const PlanResidual& r) { return r.group > 0; });
    if (groups) {
        f << "\n  Group: one of its measurements is wrong, but the network cannot tell which one, because\n"
          << "  they are checked only together. They are never left out. Measure them again.\n";
    }

    if (!data.sets.empty()) {
        f << "\nORIENTATIONS OF THE SETS OF DIRECTIONS\n  Bearing of the zero of the circle.\n\n  ";
        cell(24, "station, set"); cell(16, "[" + unit.name + "]");
        f << "sigma [" << unit.smallName << "]\n  " << std::string(56, '-') << "\n";
        for (std::size_t s = 0; s < data.sets.size(); ++s) {
            const bool used = s < e.orientations.size();
            f << "  ";
            cell(24, data.sets[s] + " ");
            cell(16, used ? fixed(e.orientations[s] * unit.perRadian, ANGLE_DECIMALS) : "-");
            f << (used ? fixed(e.sigmaOrientations[s] * unit.smallPerRadian, MM_DECIMALS) : "-") << "\n";
        }
    }

    std::vector<std::size_t> unknown;
    for (std::size_t p = 0; p < data.points.size(); ++p) {
        if (covarianceOf(e, p).trace() > 0.0) unknown.push_back(p);
    }
    f << "\nCOVARIANCE MATRIX OF THE COORDINATES [mm^2]\n";
    if (unknown.size() > MAX_MATRIX) {
        f << "  " << unknown.size() << " points, see network_" << dataset << "_covariance.csv.\n";
    } else {
        f << "  " << std::setw(12) << "";
        for (const std::size_t p : unknown) {
            for (const std::string& a : axis) cell(11, data.points[p].id + " " + a + " ");
        }
        f << "\n";
        for (const std::size_t p : unknown) {
            for (std::size_t i = 0; i < 2; ++i) {
                f << "  ";
                cell(12, data.points[p].id + " " + axis[i] + " ");
                for (const std::size_t q : unknown) {
                    for (std::size_t k = 0; k < 2; ++k) {
                        cell(11, fixed(e.covariance(static_cast<Eigen::Index>(2 * p + i),
                                                    static_cast<Eigen::Index>(2 * q + k))
                                           * TO_MM * TO_MM + 0.0, 3));
                    }
                }
                f << "\n";
            }
        }
    }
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
            const PlanPointRole r = data.points[p].role;
            id.push_back(data.points[p].id);
            role.emplace_back(free || r == PlanPointRole::NEW ? "new"
                              : r == PlanPointRole::FIXED ? "fixed" : "weighted");
            test.emplace_back(e.known[p] ? verdict(*e.known[p]) : "-");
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
        t.addText("datum", {h.datum});
        t.add("sigma0", e.sigma0);
        t.add("redundancy", static_cast<double>(e.dof));
        t.write(m_cfg.csvDir / (base + "positions.csv"));
    }
    {
        const AngleUnit          unit = angleUnit(h.angleUnit);
        std::vector<std::string> type, station, target, second, units, test;
        for (std::size_t i = 0; i < data.observations.size(); ++i) {
            const PlanObservation& o = data.observations[i];
            type.emplace_back(typeName(o.type));
            station.push_back(data.points[o.station].id);
            target.push_back(data.points[o.target].id);
            second.push_back(o.type == PlanObservationType::ANGLE ? data.points[o.secondTarget].id
                                                                  : "-");
            units.push_back(isLength(o.type) ? "mm" : unit.smallName);
            test.emplace_back(verdict(e.observations[i]));
        }
        loki::io::CsvTable t;
        t.addText("type", type);
        t.addText("station", station);
        t.addText("target", target);
        t.addText("second_target", second);
        const auto add = [&](const std::string& name, auto value) {
            std::vector<double> column;
            for (std::size_t i = 0; i < data.observations.size(); ++i) column.push_back(value(i));
            t.add(name, column);
        };
        const auto big = [&](std::size_t i) {
            return isLength(data.observations[i].type) ? 1.0 : unit.perRadian;
        };
        const auto small = [&](std::size_t i) {
            return isLength(data.observations[i].type) ? TO_MM : unit.smallPerRadian;
        };
        // The second component of a vector has its own columns, empty for the others.
        for (Eigen::Index k = 0; k < 2; ++k) {
            const std::string end = k == 0 ? "" : "_2";
            const auto        has = [&, k](std::size_t i) { return k < e.observations[i].dimension; };
            add("measured" + end, [&](std::size_t i) {
                return has(i) ? data.observations[i].value(k) * big(i) : NOT_A_NUMBER;
            });
            add("sigma" + end, [&](std::size_t i) {
                return has(i) ? std::sqrt(data.observations[i].covariance(k, k)) * small(i) : NOT_A_NUMBER;
            });
            add("correction" + end, [&](std::size_t i) {
                return has(i) ? e.observations[i].correction(k) * small(i) : NOT_A_NUMBER;
            });
            add("sigma_correction" + end, [&](std::size_t i) {
                return has(i) ? e.observations[i].sigmaCorrection(k) * small(i) : NOT_A_NUMBER;
            });
            add("sigma_adjusted" + end, [&](std::size_t i) {
                return has(i) ? e.observations[i].sigmaAdjusted(k) * small(i) : NOT_A_NUMBER;
            });
            add("gross_error" + end, [&](std::size_t i) {
                return has(i) ? e.observations[i].grossError(k) * small(i) : NOT_A_NUMBER;
            });
        }
        t.addText("unit", units);
        add("redundancy", [&](std::size_t i) { return e.observations[i].redundancy; });
        add("p_value", [&](std::size_t i) { return e.observations[i].pValue; });
        add("detectable", [&](std::size_t i) { return e.observations[i].detectable * small(i); });
        add("influence_m", [&](std::size_t i) { return e.observations[i].influence; });
        t.addText("test", test);
        add("group", [&](std::size_t i) { return static_cast<double>(e.observations[i].group); });
        t.add("significance", c.significance);
        t.add("power", h.power);
        t.write(m_cfg.csvDir / (base + "measurements.csv"));
    }
    {
        // Upper triangle: a line for each pair of coordinates that are not fixed.
        const std::array<const char*, 2> axis = c.planeAxes == "yx" ? std::array{" Y", " X"}
                                                                    : std::array{" E", " N"};
        std::vector<std::string>  names, a, b;
        std::vector<Eigen::Index> rows;
        std::vector<double>       covariance, correlation;
        for (std::size_t p = 0; p < data.points.size(); ++p) {
            if (!(covarianceOf(e, p).trace() > 0.0)) continue;
            for (std::size_t k = 0; k < 2; ++k) {
                names.push_back(data.points[p].id + axis[k]);
                rows.push_back(static_cast<Eigen::Index>(2 * p + k));
            }
        }
        for (std::size_t i = 0; i < rows.size(); ++i) {
            for (std::size_t k = i; k < rows.size(); ++k) {
                const double v = e.covariance(rows[i], rows[k]);
                const double s = std::sqrt(e.covariance(rows[i], rows[i]) * e.covariance(rows[k], rows[k]));
                a.push_back(names[i]);
                b.push_back(names[k]);
                covariance.push_back(v);
                correlation.push_back(s > 0.0 ? std::clamp(v / s, -1.0, 1.0) : NOT_A_NUMBER);
            }
        }
        if (names.empty()) return;          // an exact fit has no accuracy
        loki::io::CsvTable t;
        t.addText("point_1", a);
        t.addText("point_2", b);
        t.add("covariance_m2", covariance);
        t.add("correlation", correlation);
        t.write(m_cfg.csvDir / (base + "covariance.csv"));
    }
}

} // namespace loki::geodesy
