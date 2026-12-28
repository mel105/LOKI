/**
 * @file helmertReport.cpp
 * @brief Protocol and CSV files of HelmertAnalyzer.
 */
#include <loki/geodesy/helmertAnalyzer.hpp>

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
#include <limits>
#include <numbers>

using namespace loki;
using namespace loki::geodesyreport;

namespace loki::geodesy {

namespace {

constexpr double RAD2ARCSEC   = 180.0 * 3600.0 / std::numbers::pi;
constexpr double PPM          = 1.0e6;
constexpr double NOT_A_NUMBER = std::numeric_limits<double>::quiet_NaN();
constexpr int    M_DECIMALS   = 4;
constexpr int    DEG_DECIMALS = 10;

/// Parameters in the units and the convention of the output.
struct ReportedParameter {
    const char* name;
    const char* unit;
    double      value;
    double      sigma;
    int         decimals;
};

/// Factors from metres, radians and the plain scale to the output, with the sign convention.
Eigen::Matrix<double, HELMERT_PARAMETERS, 1> outputFactors(bool coordinateFrame)
{
    const double r = coordinateFrame ? -RAD2ARCSEC : RAD2ARCSEC;
    Eigen::Matrix<double, HELMERT_PARAMETERS, 1> f;
    f << 1.0, 1.0, 1.0, r, r, r, PPM;
    return f;
}

std::array<ReportedParameter, HELMERT_PARAMETERS> reported(const HelmertEstimate& e,
                                                           bool coordinateFrame)
{
    const std::array names{"TX", "TY", "TZ", "RX", "RY", "RZ", "scale"};
    const auto       f = outputFactors(coordinateFrame);
    Eigen::Matrix<double, HELMERT_PARAMETERS, 1> v;
    v << e.transform.translation, e.transform.rotation, e.transform.scale;

    std::array<ReportedParameter, HELMERT_PARAMETERS> out{};
    for (int i = 0; i < HELMERT_PARAMETERS; ++i) {
        const char* unit = i < 3 ? "m" : i < 6 ? "arcsec" : "ppm";
        out[static_cast<std::size_t>(i)] = {names[static_cast<std::size_t>(i)], unit, v(i) * f(i) + 0.0,
                                            std::sqrt(std::max(0.0, e.covariance(i, i))) * std::abs(f(i)),
                                            i < 3 ? 5 : i < 6 ? 8 : 6};
    }
    return out;
}

/// Correlation of two parameters; NaN when one of them is fixed.
double correlation(const HelmertEstimate& e, bool coordinateFrame, int i, int k)
{
    const double s = std::sqrt(e.covariance(i, i) * e.covariance(k, k));
    if (!(s > 0.0)) return NOT_A_NUMBER;
    const auto f = outputFactors(coordinateFrame);
    return std::clamp(e.covariance(i, k) / s, -1.0, 1.0) * std::copysign(1.0, f(i) * f(k));
}

Eigen::Vector3d sigmas(const Eigen::Matrix3d& covariance)
{
    return covariance.diagonal().cwiseMax(0.0).cwiseSqrt();
}

/// Rotation of a residual to east, north, up; identity for points that are not on the Earth.
Eigen::Matrix3d localAxes(const HelmertPoint& p)
{
    return p.geodetic ? ecefEnuRotMat(p.geodetic->lat, p.geodetic->lon) : Eigen::Matrix3d::Identity();
}

std::string systemOf(const HelmertSystemConfig& c)
{
    if (c.input.coordSystem == "geod") return "geodetic coordinates, ellipsoid " + c.ellipsoid;
    return "Cartesian coordinates";
}

const char* verdict(const HelmertResidual& r)
{
    if (!r.used) return "left out";
    if (std::isnan(r.pValue)) return "cannot be tested";
    return r.suspicious ? "SUSPICIOUS" : "ok";
}

} // namespace

// -----------------------------------------------------------------------------
//  Protocol
// -----------------------------------------------------------------------------

void HelmertAnalyzer::_writeProtocol(const HelmertResult& result, const std::string& dataset) const
{
    std::filesystem::create_directories(m_cfg.protocolsDir);
    const std::filesystem::path path = m_cfg.protocolsDir / ("helmert_" + dataset + "_protocol.txt");
    std::ofstream f(path);
    if (!f.is_open()) throw IoException("HelmertAnalyzer: cannot write " + path.string());

    const HelmertConfig&   c     = m_cfg.helmert;
    const HelmertEstimate& e     = result.estimate;
    const bool             frame = c.rotationConvention == "coordinate_frame";
    const std::string      rule(100, '=');
    const auto cell = [&f](int width, const std::string& text) { f << std::setw(width) << text; };
    const auto left = static_cast<std::size_t>(
        std::count_if(e.points.begin(), e.points.end(), [](const auto& r) { return !r.used; }));

    f << std::left << rule << "\n  LOKI HELMERT PROTOCOL\n" << rule << "\n"
      << "  Source           : " << c.source.input.file << ", " << systemOf(c.source) << "\n"
      << "  Target           : " << c.target.input.file << ", " << systemOf(c.target) << "\n"
      << "  Identical points : " << e.points.size() << ", left out " << left << "\n"
      << "  Points to convert: " << result.points.size() - e.points.size() << "\n"
      << "  Accuracy of input: " << (result.knownAccuracy ? "from the files"
                                     : "not given, all coordinates have the same weight") << "\n"
      << "  Redundancy       : " << e.dof << "\n";
    if (result.knownAccuracy) {
        f << "  Sigma0           : " << fixed(e.sigma0, 4)
          << " (1 = the points fit as well as their accuracy says)\n";
        if (e.dof > 0) {
            f << "  Test of sigma0   : p-value " << fixed(e.globalPValue, 4)
              << (e.globalPValue < c.significance
                      ? ", the given accuracy does not agree with the fit\n"
                      : ", the given accuracy agrees with the fit\n");
        }
        f << "  Accuracy below   : " << (c.variance == "a_posteriori" && e.dof > 0
                                             ? "multiplied by sigma0 (a posteriori)"
                                             : "from the given accuracy (a priori)") << "\n";
    } else {
        f << "  Sigma of a coord.: " << fixed(e.sigma0, M_DECIMALS + 1) << " m, estimated from the fit\n";
    }

    f << "\nPARAMETERS\n"
      << "  target = T + (1 + scale) * R * source, "
      << (frame ? "R = Rz(-RZ) * Ry(-RY) * Rx(-RX), coordinate frame convention.\n"
                : "R = Rz(RZ) * Ry(RY) * Rx(RX), position vector convention.\n")
      << "  The other convention has the opposite signs of all three angles.\n\n  ";
    cell(10, "parameter"); cell(22, "value"); cell(18, "sigma"); cell(10, "unit"); f << "value/sigma\n  "
      << std::string(72, '-') << "\n";
    for (const ReportedParameter& p : reported(e, frame)) {
        f << "  ";
        cell(10, p.name); cell(22, fixed(p.value, p.decimals));
        cell(18, p.sigma > 0.0 ? fixed(p.sigma, p.decimals) : "fixed");
        cell(10, p.unit);
        f << (p.sigma > 0.0 ? fixed(std::abs(p.value) / p.sigma, 1) : "") << "\n";
    }
    f << "\n  Shift at the centroid of the points (does not depend on the rotations):\n";
    const Eigen::Vector3d cs = sigmas(e.centroidCovariance);
    for (int i = 0; i < 3; ++i) {
        f << "    d" << "XYZ"[i] << " = " << std::setw(18) << fixed(e.centroidShift(i), 5) << "m, sigma "
          << fixed(cs(i), 5) << " m\n";
    }

    f << "\n  Matrix (1 + scale) * R:\n";
    const Eigen::Matrix3d m = e.transform.matrix();
    for (int i = 0; i < 3; ++i) {
        f << "    ";
        for (int k = 0; k < 3; ++k) cell(22, fixed(m(i, k), 15));
        f << "\n";
    }

    f << "\n  Correlations:\n    " << std::setw(8) << "";
    const auto parameters = reported(e, frame);
    for (const ReportedParameter& p : parameters) cell(9, p.name);
    f << "\n";
    for (int i = 0; i < HELMERT_PARAMETERS; ++i) {
        f << "    ";
        cell(8, parameters[static_cast<std::size_t>(i)].name);
        for (int k = 0; k <= i; ++k) cell(9, fixed(correlation(e, frame, i, k), 3));
        f << "\n";
    }

    f << "\nRESIDUALS OF THE IDENTICAL POINTS\n"
      << "  Target minus transformed source [m]"
      << (result.onEarth ? ", to the east, north and up.\n" : " in the axes X, Y, Z.\n")
      << "  Redundancy: share of an error of the point that its residual shows, 0 - 1.\n"
      << "  p-value: chance of such residuals without a gross error, test level "
      << c.significance << ".\n\n  ";
    cell(14, "point");
    for (const char* n : result.onEarth ? std::array{"east", "north", "up"} : std::array{"dX", "dY", "dZ"}) cell(12, n);
    cell(12, "length"); cell(12, "redundancy"); cell(12, "p-value"); f << "test\n  "
      << std::string(98, '-') << "\n";
    for (const HelmertPoint& p : result.points) {
        if (!p.residual) continue;
        const HelmertResidual& r = e.points[*p.residual];
        f << "  ";
        cell(14, p.id + " ");
        for (const double v : Eigen::Vector3d(localAxes(p) * r.residual)) cell(12, fixed(v, M_DECIMALS));
        cell(12, fixed(r.residual.norm(), M_DECIMALS));
        cell(12, fixed(r.redundancy, 2));
        cell(12, fixed(r.pValue, 5));
        f << verdict(r) << "\n";
    }

    if (result.points.size() > e.points.size()) {
        f << "\nTRANSFORMED POINTS\n"
          << "  The accuracy has the part of the parameters"
          << (result.knownAccuracy ? " and of the source coordinates.\n\n  "
                                   : " only, the source file has none.\n\n  ");
        cell(14, "point"); cell(18, "X [m]"); cell(18, "Y [m]"); cell(18, "Z [m]");
        cell(10, "sigma X"); cell(10, "sigma Y"); f << "sigma Z [m]\n  " << std::string(98, '-') << "\n";
        for (const HelmertPoint& p : result.points) {
            if (p.residual) continue;
            f << "  ";
            cell(14, p.id + " ");
            for (const double v : p.transformed) cell(18, fixed(v, M_DECIMALS));
            const Eigen::Vector3d s = sigmas(*p.covariance);
            cell(10, fixed(s.x(), M_DECIMALS)); cell(10, fixed(s.y(), M_DECIMALS));
            f << fixed(s.z(), M_DECIMALS) << "\n";
        }
        if (result.onEarth) {
            f << "\n  Geodetic coordinates, ellipsoid " << c.target.ellipsoid << ":\n\n  ";
            cell(14, "point"); cell(18, "lat [deg]"); cell(18, "lon [deg]"); f << "h [m]\n  "
              << std::string(62, '-') << "\n";
            for (const HelmertPoint& p : result.points) {
                if (p.residual) continue;
                f << "  ";
                cell(14, p.id + " "); cell(18, fixed(p.geodetic->lat, DEG_DECIMALS));
                cell(18, fixed(p.geodetic->lon, DEG_DECIMALS));
                f << fixed(p.geodetic->h, M_DECIMALS) << "\n";
            }
        }
    }
    f << "\n" << rule << "\n";
    LOKI_INFO("HelmertAnalyzer: protocol written to " + path.string());
}

// -----------------------------------------------------------------------------
//  CSV
// -----------------------------------------------------------------------------

void HelmertAnalyzer::_writeCsv(const HelmertResult& result, const std::string& dataset) const
{
    const std::string      base  = "helmert_" + dataset + "_";
    const HelmertEstimate& e     = result.estimate;
    const bool             frame = m_cfg.helmert.rotationConvention == "coordinate_frame";
    {
        std::vector<std::string> names, units;
        std::vector<double>      values, sigma;
        for (const ReportedParameter& p : reported(e, frame)) {
            names.emplace_back(p.name);
            units.emplace_back(p.unit);
            values.push_back(p.value);
            sigma.push_back(p.sigma);
        }
        loki::io::CsvTable table;
        table.addText("parameter", names);
        table.add("value", values);
        table.add("sigma", sigma);
        table.addText("unit", units);
        for (int k = 0; k < HELMERT_PARAMETERS; ++k) {
            std::vector<double> column;
            for (int i = 0; i < HELMERT_PARAMETERS; ++i) column.push_back(correlation(e, frame, i, k));
            table.add("correlation_" + names[static_cast<std::size_t>(k)], column);
        }
        table.add("sigma0", e.sigma0);
        table.add("redundancy", static_cast<double>(e.dof));
        table.addText("rotation_convention", {m_cfg.helmert.rotationConvention});
        table.write(m_cfg.csvDir / (base + "parameters.csv"));
    }

    std::vector<std::string> id, role;
    for (const HelmertPoint& p : result.points) {
        id.push_back(p.id);
        role.emplace_back(!p.residual ? "transformed"
                          : !e.points[*p.residual].used ? "left_out" : "identical");
    }
    loki::io::CsvTable table;
    table.addText("point", id);
    table.addText("role", role);
    // One number of every point; NaN where it has no meaning.
    const auto add = [&](const std::string& name, auto value) {
        std::vector<double> column;
        for (const HelmertPoint& p : result.points) column.push_back(value(p));
        table.add(name, column);
    };
    for (int k = 0; k < 3; ++k) {
        const char axis = "xyz"[k];
        add(std::string(1, axis) + "_m", [k](const HelmertPoint& p) { return p.transformed(k); });
    }
    if (result.onEarth) {
        add("lat_deg", [](const HelmertPoint& p) { return p.geodetic->lat; });
        add("lon_deg", [](const HelmertPoint& p) { return p.geodetic->lon; });
        add("h_m", [](const HelmertPoint& p) { return p.geodetic->h; });
    }
    for (int i = 0; i < 3; ++i) {
        for (int k = i; k < 3; ++k) {
            add(std::string("cov_") + "xyz"[i] + "xyz"[k] + "_m2", [i, k](const HelmertPoint& p) {
                return p.covariance ? (*p.covariance)(i, k) : NOT_A_NUMBER;
            });
        }
    }
    // Residuals and their standard deviations in the axes of the plots.
    const auto addResiduals = [&](const std::string& axes, auto rotation) {
        for (int k = 0; k < 3; ++k) {
            const std::string axis(1, axes[static_cast<std::size_t>(k)]);
            add("residual_" + axis + "_m", [&, k](const HelmertPoint& p) {
                return p.residual ? (rotation(p) * e.points[*p.residual].residual)(k) : NOT_A_NUMBER;
            });
            add("sigma_residual_" + axis + "_m", [&, k](const HelmertPoint& p) {
                if (!p.residual) return NOT_A_NUMBER;
                const Eigen::Matrix3d r = rotation(p);
                return sigmas(r * e.points[*p.residual].covariance * r.transpose())(k);
            });
        }
    };
    addResiduals("xyz", [](const HelmertPoint&) -> Eigen::Matrix3d { return Eigen::Matrix3d::Identity(); });
    if (result.onEarth) addResiduals("enu", localAxes);
    add("redundancy", [&](const HelmertPoint& p) {
        return p.residual ? e.points[*p.residual].redundancy : NOT_A_NUMBER;
    });
    add("p_value", [&](const HelmertPoint& p) {
        return p.residual ? e.points[*p.residual].pValue : NOT_A_NUMBER;
    });
    table.add("significance", m_cfg.helmert.significance);
    table.add("sigma0", e.sigma0);
    table.write(m_cfg.csvDir / (base + "points.csv"));
}

} // namespace loki::geodesy
