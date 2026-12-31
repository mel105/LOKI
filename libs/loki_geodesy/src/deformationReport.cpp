/**
 * @file deformationReport.cpp
 * @brief Protocol and CSV files of DeformationAnalyzer.
 */
#include <loki/geodesy/deformationAnalyzer.hpp>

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
#include <iomanip>
#include <numbers>

using namespace loki;
using namespace loki::geodesyreport;

namespace loki::geodesy {

namespace {

constexpr double TO_MM       = 1000.0;
constexpr double TO_PPM      = 1.0e6;
constexpr double TO_DEG      = 180.0 / std::numbers::pi;
constexpr double TO_ARCSEC   = 3600.0 * TO_DEG;
constexpr int    MM_DECIMALS = 2;

std::string mm(double metres) { return fixed(metres * TO_MM + 0.0, MM_DECIMALS); }

const char* statusName(PointStatus s)
{
    switch (s) {
        case PointStatus::STABLE:  return "stable";
        case PointStatus::UNCLEAR: return "not significant";
        case PointStatus::MOVED:   return "MOVED";
        case PointStatus::FIXED:   break;
    }
    return "fixed";
}

const char* datumText(const std::string& datum)
{
    if (datum == "shift") return "two shifts between the epochs are estimated";
    if (datum == "rigid") return "two shifts and a rotation between the epochs are estimated";
    if (datum == "similarity") return "two shifts, a rotation and a scale between the epochs are estimated";
    return "both epochs are in one system";
}

double bearingDeg(const Eigen::Vector2d& d)
{
    const double b = std::atan2(d.x(), d.y()) * TO_DEG;
    return b < 0.0 ? b + 360.0 : b;
}

std::string testText(const GroupTest& t, double significance, const char* yes, const char* no)
{
    if (t.dimension < 1) return "not possible, there is no redundancy";
    return "p-value " + fixed(t.pValue, 5) + ", " + (t.pValue < significance ? no : yes);
}

} // namespace

// -----------------------------------------------------------------------------
//  Protocol
// -----------------------------------------------------------------------------

void DeformationAnalyzer::_writeProtocol(const DeformationData& data, const DeformationResult& r) const
{
    std::filesystem::create_directories(m_cfg.protocolsDir);
    const std::filesystem::path path =
        m_cfg.protocolsDir / ("deformation_" + data.dataset + "_protocol.txt");
    std::ofstream f(path);
    if (!f.is_open()) throw IoException("DeformationAnalyzer: cannot write " + path.string());

    const DeformationConfig&         c     = m_cfg.deformation;
    const EpochComparison&           e     = r.epochs;
    const bool                       south = c.planeAxes == "yx";
    const std::array<std::string, 2> axis  = south ? std::array<std::string, 2>{"Y", "X"}
                                                   : std::array<std::string, 2>{"E", "N"};
    const bool                       fitted = c.datum != "given";
    const std::string                rule(120, '=');
    const std::string                line(118, '-');
    const auto cell  = [&f](int width, const std::string& text) { f << std::setw(width) << text; };
    const auto count = [&](PointStatus s) {
        return std::count_if(e.points.begin(), e.points.end(),
                             [s](const PointMovement& m) { return m.status == s; });
    };
    const auto names = [&](const char* title, const std::vector<std::string>& ids) {
        if (ids.empty()) return;
        f << title;
        for (const std::string& id : ids) f << " " << id;
        f << "\n";
    };

    f << std::left << rule << "\n  LOKI DEFORMATION PROTOCOL\n" << rule << "\n"
      << "  Epoch 1          : " << c.epoch1.file << "\n"
      << "  Epoch 2          : " << c.epoch2.file << "\n"
      << "  Common points    : " << data.ids.size() << "\n";
    names("  Only in epoch 1  :", data.onlyFirst);
    names("  Only in epoch 2  :", data.onlySecond);
    f << "  System           : " << datumText(c.datum) << "\n";
    names("  May be stable    :", c.referencePoints);
    f << "  Accuracy         : "
      << (r.dof > 0 ? "estimated from " + std::to_string(r.dof) + " redundant measurements (F tests)"
                    : std::string("known (chi-square tests)")) << "\n"
      << "  Result           : " << count(PointStatus::MOVED) << " moved, "
      << count(PointStatus::STABLE) << " stable, " << count(PointStatus::UNCLEAR)
      << " not significant, " << count(PointStatus::FIXED) << " fixed\n";

    f << "\nDID ANYTHING MOVE\n"
      << "  Test of all points   : "
      << testText(e.congruence, c.significance, "no movement was found", "something moved") << "\n";
    if (fitted && !e.stableFound) {
        f << "  No group of stable points was found. The movements below are relative to the mean of all\n"
          << "  reference points and their tests say little. The strain does not depend on it.\n";
    } else if (!e.removed.empty()) {
        f << "  Test without moved   : "
          << testText(e.stable, c.significance, "the other points are stable", "the others moved too")
          << "\n  Found in this order  :";
        for (const std::size_t p : e.removed) f << " " << data.ids[p];
        f << "\n";
        if (fitted && 2 * e.removed.size() > (c.referencePoints.empty() ? data.ids.size()
                                                                        : c.referencePoints.size())) {
            f << "  More than half of the points moved. Check that the stable ones are really stable.\n";
        }
    }

    if (fitted) {
        f << "\nSYSTEM OF EPOCH 2 MINUS SYSTEM OF EPOCH 1 (from the stable points, already removed)\n"
          << "  Shift " << axis[0] << "          : " << mm(e.datum(0)) << " mm, sigma "
          << mm(e.sigmaDatum(0)) << "\n"
          << "  Shift " << axis[1] << "          : " << mm(e.datum(1)) << " mm, sigma "
          << mm(e.sigmaDatum(1)) << "\n";
        if (c.datum != "shift") {
            f << "  Rotation         : " << fixed(e.datum(2) * TO_ARCSEC + 0.0, 3)
              << " arcsec clockwise, sigma " << fixed(e.sigmaDatum(2) * TO_ARCSEC, 3) << "\n";
        }
        if (c.datum == "similarity") {
            f << "  Scale            : " << fixed(e.datum(3) * TO_PPM + 0.0, 3) << " ppm, sigma "
              << fixed(e.sigmaDatum(3) * TO_PPM, 3) << "\n";
        }
    }

    f << "\nMOVEMENTS FROM EPOCH 1 TO EPOCH 2\n"
      << "  Azimuth from the " << (south ? "X" : "N") << " axis. Ellipse: errors of the movement, "
      << fixed(100.0 * c.confidenceLevel, 1) << " %. p-value: chance of such a movement of a stable\n"
      << "  point, test level " << c.significance << ". Detect.: movement found in every direction with a "
      << "probability of " << fixed(100.0 * c.power, 0) << " %.\n\n  ";
    cell(14, "point"); cell(11, "d" + axis[0] + " [mm]"); cell(11, "d" + axis[1] + " [mm]");
    cell(13, "length [mm]"); cell(12, "az. [deg]"); cell(10, "a [mm]"); cell(10, "b [mm]");
    cell(12, "az. [deg]"); cell(10, "p-value"); cell(9, "detect.");
    f << "result\n  " << line << "\n";
    for (std::size_t p = 0; p < data.ids.size(); ++p) {
        const PointMovement& m = e.points[p];
        const PlanEllipse    s = planEllipse(m.covariance, c.confidenceLevel);
        f << "  ";
        cell(14, data.ids[p] + " ");
        cell(11, mm(m.movement.x())); cell(11, mm(m.movement.y())); cell(13, mm(m.movement.norm()));
        cell(12, m.movement.norm() > 0.0 ? fixed(bearingDeg(m.movement), 1) : "-");
        cell(10, mm(s.a)); cell(10, mm(s.b)); cell(12, fixed(s.azimuthRad * TO_DEG, 1));
        cell(10, fixed(m.pValue, 5)); cell(9, mm(m.detectable));
        f << statusName(m.status) << "\n";
    }

    f << "\nSTRAIN OF THE WHOLE AREA\n";
    if (!r.strain) {
        f << "  Cannot be computed, at least 3 points with an accuracy that are not on a line are needed.\n";
    } else {
        const StrainEstimate& s     = *r.strain;
        const auto            value = [&f](const char* name, const StrainValue& v, double unit, int decimals,
                                           const std::string& text) {
            f << "  " << std::setw(22) << name << std::right << std::setw(11)
              << fixed(v.value * unit + 0.0, decimals) << "  +- " << std::setw(9)
              << fixed(v.sigma * unit, decimals) << std::left << "  " << text << "\n";
        };
        f << "  1 ppm = 1 mm per 1 km, positive = extension.\n\n";
        value("largest extension", s.largest, TO_PPM, 3, "ppm");
        value("smallest extension", s.smallest, TO_PPM, 3, "ppm");
        value("azimuth of largest", s.bearing, TO_DEG, 1, "deg, - = the direction is not known");
        value("change of the area", s.dilatation, TO_PPM, 3, "ppm");
        value("largest shear", s.shear, TO_PPM, 3, "ppm");
        value("rotation", s.rotation, TO_ARCSEC, 3, std::string("arcsec clockwise")
              + (fitted ? ", relative to the stable points" : ""));
        for (Eigen::Index i = 0; i < 3; ++i) {
            const std::string name = "e " + (i == 1 ? axis[1] : axis[0]) + (i == 0 ? axis[0] : axis[1]);
            value(name.c_str(), {s.tensor(i), std::sqrt(std::max(0.0, s.covariance(i, i)))}, TO_PPM, 3, "ppm");
        }
        f << "\n  Is there any strain  : p-value " << fixed(s.pValue, 5)
          << (s.pValue < c.significance ? ", yes\n" : ", it is not larger than the errors\n");
        if (s.dof > 0) {
            f << "  Same everywhere      : p-value " << fixed(s.homogeneityPValue, 5) << ", sigma0 "
              << fixed(s.sigma0, 3)
              << (s.homogeneityPValue < c.significance ? ", no, look at the triangles\n" : ", yes\n");
        }
        if (s.scaled) f << "  The accuracy above is multiplied by sigma0.\n";
        if (c.datum == "similarity") {
            f << "  The scale was estimated: an extension common to all stable points cannot be seen.\n";
        }
    }

    if (!r.triangles.empty()) {
        f << "\nSTRAIN OF THE TRIANGLES [ppm, deg, arcsec]\n\n  ";
        cell(28, "points"); cell(10, "largest"); cell(9, "+-"); cell(10, "smallest"); cell(9, "+-");
        cell(9, "azimuth"); cell(8, "+-"); cell(10, "area"); cell(9, "+-"); cell(10, "rotation");
        f << "p-value\n  " << line << "\n";
        for (const TriangleStrain& t : r.triangles) {
            const StrainEstimate& s = t.strain;
            f << "  ";
            cell(28, data.ids[t.points[0]] + " - " + data.ids[t.points[1]] + " - " + data.ids[t.points[2]]
                         + " ");
            for (const StrainValue& v : {s.largest, s.smallest}) {
                cell(10, fixed(v.value * TO_PPM + 0.0, 2)); cell(9, fixed(v.sigma * TO_PPM, 2));
            }
            cell(9, fixed(s.bearing.value * TO_DEG, 1)); cell(8, fixed(s.bearing.sigma * TO_DEG, 1));
            cell(10, fixed(s.dilatation.value * TO_PPM + 0.0, 2));
            cell(9, fixed(s.dilatation.sigma * TO_PPM, 2));
            cell(10, fixed(s.rotation.value * TO_ARCSEC + 0.0, 2));
            f << fixed(s.pValue, 5) << (s.pValue < c.significance ? " STRAIN" : "") << "\n";
        }
    }
    f << "\n" << rule << "\n";
    LOKI_INFO("DeformationAnalyzer: protocol written to " + path.string());
}

// -----------------------------------------------------------------------------
//  CSV
// -----------------------------------------------------------------------------

void DeformationAnalyzer::_writeCsv(const DeformationData& data, const DeformationResult& r) const
{
    const DeformationConfig& c    = m_cfg.deformation;
    const std::string        base = "deformation_" + data.dataset + "_";
    {
        const std::vector<PointMovement>& points = r.epochs.points;
        loki::io::CsvTable                t;
        std::vector<std::string>          status;
        for (const PointMovement& m : points) status.emplace_back(statusName(m.status));
        t.addText("point", data.ids);
        t.addText("result", status);
        const auto add = [&](const std::string& name, auto value) {
            std::vector<double> column;
            for (std::size_t p = 0; p < points.size(); ++p) column.push_back(value(p));
            t.add(name, column);
        };
        const auto ellipse = [&](std::size_t p) { return planEllipse(points[p].covariance, c.confidenceLevel); };
        add("x_m", [&](std::size_t p) { return data.first[p].x(); });
        add("y_m", [&](std::size_t p) { return data.first[p].y(); });
        add("movement_x_m", [&](std::size_t p) { return points[p].movement.x(); });
        add("movement_y_m", [&](std::size_t p) { return points[p].movement.y(); });
        add("sigma_x_m", [&](std::size_t p) { return std::sqrt(points[p].covariance(0, 0)); });
        add("sigma_y_m", [&](std::size_t p) { return std::sqrt(points[p].covariance(1, 1)); });
        add("covariance_xy_m2", [&](std::size_t p) { return points[p].covariance(0, 1); });
        add("ellipse_a_m", [&](std::size_t p) { return ellipse(p).a; });
        add("ellipse_b_m", [&](std::size_t p) { return ellipse(p).b; });
        add("ellipse_azimuth_deg", [&](std::size_t p) { return ellipse(p).azimuthRad * TO_DEG; });
        add("p_value", [&](std::size_t p) { return points[p].pValue; });
        add("detectable_m", [&](std::size_t p) { return points[p].detectable; });
        t.add("confidence", c.confidenceLevel);
        t.add("significance", c.significance);
        t.add("power", c.power);
        t.addText("axes", {c.planeAxes});
        t.addText("datum", {c.datum});
        t.write(m_cfg.csvDir / (base + "points.csv"));
    }

    // The whole area first, then the triangles.
    std::vector<const StrainEstimate*>     rows;
    std::array<std::vector<std::string>, 3> corners;
    std::vector<std::string>               region;
    if (r.strain) {
        rows.push_back(&*r.strain);
        region.emplace_back("area");
        for (auto& corner : corners) corner.emplace_back("-");
    }
    for (const TriangleStrain& triangle : r.triangles) {
        rows.push_back(&triangle.strain);
        region.emplace_back("triangle");
        for (std::size_t k = 0; k < 3; ++k) corners[k].push_back(data.ids[triangle.points[k]]);
    }
    const std::filesystem::path path = m_cfg.csvDir / (base + "strain.csv");
    if (rows.empty()) {
        std::filesystem::remove(path);      // a table of an earlier run would not belong here
        return;
    }
    loki::io::CsvTable t;
    t.addText("region", region);
    for (std::size_t k = 0; k < 3; ++k) t.addText("point_" + std::to_string(k + 1), corners[k]);
    const auto add = [&](const std::string& name, auto value) {
        std::vector<double> column;
        for (const StrainEstimate* s : rows) column.push_back(value(*s));
        t.add(name, column);
    };
    const auto addValue = [&](const std::string& name, StrainValue StrainEstimate::* member, double unit) {
        add(name, [&](const StrainEstimate& s) { return (s.*member).value * unit; });
        add("sigma_" + name, [&](const StrainEstimate& s) { return (s.*member).sigma * unit; });
    };
    add("x_m", [](const StrainEstimate& s) { return s.centre.x(); });
    add("y_m", [](const StrainEstimate& s) { return s.centre.y(); });
    const std::array<const char*, 3> tensor{"e_xx_ppm", "e_yy_ppm", "e_xy_ppm"};
    for (Eigen::Index i = 0; i < 3; ++i) {
        const std::string name = tensor[static_cast<std::size_t>(i)];
        add(name, [i](const StrainEstimate& s) { return s.tensor(i) * TO_PPM; });
        add("sigma_" + name, [i](const StrainEstimate& s) {
            return std::sqrt(std::max(0.0, s.covariance(i, i))) * TO_PPM;
        });
    }
    addValue("largest_ppm", &StrainEstimate::largest, TO_PPM);
    addValue("smallest_ppm", &StrainEstimate::smallest, TO_PPM);
    addValue("azimuth_deg", &StrainEstimate::bearing, TO_DEG);
    addValue("dilatation_ppm", &StrainEstimate::dilatation, TO_PPM);
    addValue("shear_ppm", &StrainEstimate::shear, TO_PPM);
    addValue("rotation_arcsec", &StrainEstimate::rotation, TO_ARCSEC);
    add("p_value", [](const StrainEstimate& s) { return s.pValue; });
    add("homogeneity_p_value", [](const StrainEstimate& s) { return s.homogeneityPValue; });
    t.add("significance", c.significance);
    t.write(path);
}

} // namespace loki::geodesy
