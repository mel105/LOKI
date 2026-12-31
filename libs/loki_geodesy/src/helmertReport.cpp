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
constexpr double RAD2DEG      = 180.0 / std::numbers::pi;
constexpr double PPM          = 1.0e6;
constexpr double NOT_A_NUMBER = std::numeric_limits<double>::quiet_NaN();
constexpr int    M_DECIMALS   = 4;
constexpr int    DEG_DECIMALS = 10;

/// Parameters in the units and the convention of the output.
struct ReportedParameter {
    std::string name;
    std::string unit;
    double      factor;      // from metres, radians and the plain scale, with the sign
    double      value;
    double      sigma;
    int         decimals;
};

std::vector<ReportedParameter> reported(const HelmertEstimate& e, bool coordinateFrame)
{
    std::vector<ReportedParameter> out;
    for (const std::string& name : parameterNames(e.model)) {
        ReportedParameter p{name, "m", 1.0, 0.0, 0.0, 5};
        if (name == "scale") {
            p.unit = "ppm"; p.factor = PPM; p.decimals = 6;
        } else if (name == "R") {
            p.unit = "deg"; p.factor = RAD2DEG; p.decimals = DEG_DECIMALS;
        } else if (name[0] == 'R') {
            p.unit = "arcsec"; p.factor = coordinateFrame ? -RAD2ARCSEC : RAD2ARCSEC; p.decimals = 8;
        } else if (name[0] == 'A') {
            p.unit = "-"; p.decimals = 12;
        }
        const auto i = static_cast<Eigen::Index>(out.size());
        p.value = e.parameters(i) * p.factor + 0.0;
        p.sigma = std::sqrt(std::max(0.0, e.covariance(i, i))) * std::abs(p.factor);
        out.push_back(p);
    }
    return out;
}

/// Correlation of two parameters; NaN when one of them is fixed.
double correlation(const HelmertEstimate& e, const std::vector<ReportedParameter>& p,
                   std::size_t i, std::size_t k)
{
    const auto   r = static_cast<Eigen::Index>(i);
    const auto   c = static_cast<Eigen::Index>(k);
    const double s = std::sqrt(e.covariance(r, r) * e.covariance(c, c));
    if (!(s > 0.0)) return NOT_A_NUMBER;
    return std::clamp(e.covariance(r, c) / s, -1.0, 1.0)
           * std::copysign(1.0, p[i].factor * p[k].factor);
}

/// Geometric meaning of the affine matrix with standard deviations.
std::vector<ReportedParameter> affineGeometry(const HelmertEstimate& e)
{
    const Eigen::Matrix2d a  = e.transform.matrix;
    const double          mx = a.col(0).norm();
    const double          my = a.col(1).norm();
    const double          rx = std::atan2(a(1, 0), a(0, 0));     // direction of the new X axis
    const double          ry = std::atan2(a(1, 1), a(0, 1));     // direction of the new Y axis
    // Derivatives by A11, A12, A21, A22.
    Eigen::Matrix4d j = Eigen::Matrix4d::Zero();
    j.row(0) << a(0, 0) / mx, 0.0, a(1, 0) / mx, 0.0;
    j.row(1) << 0.0, a(0, 1) / my, 0.0, a(1, 1) / my;
    j.row(2) << -a(1, 0) / (mx * mx), 0.0, a(0, 0) / (mx * mx), 0.0;
    j.row(3) << 0.0, -a(1, 1) / (my * my), 0.0, a(0, 1) / (my * my);
    j.row(3) -= j.row(2);
    const Eigen::Matrix4d c = j * e.covariance.bottomRightCorner<4, 4>() * j.transpose();
    const Eigen::Vector4d s = c.diagonal().cwiseMax(0.0).cwiseSqrt();
    const double angle = std::remainder(ry - rx, 2.0 * std::numbers::pi);
    return {{"scale of X", "ppm", PPM, (mx - 1.0) * PPM, s(0) * PPM, 4},
            {"scale of Y", "ppm", PPM, (my - 1.0) * PPM, s(1) * PPM, 4},
            {"rotation of X", "deg", RAD2DEG, rx * RAD2DEG, s(2) * RAD2DEG, 8},
            {"X to Y angle", "deg", RAD2DEG, angle * RAD2DEG, s(3) * RAD2DEG, 8}};
}

CoordVector sigmas(const CoordMatrix& covariance)
{
    return covariance.diagonal().cwiseMax(0.0).cwiseSqrt();
}

/// Rotation of a residual to east, north, up; identity for plane and local coordinates.
CoordMatrix localAxes(const HelmertPoint& p)
{
    const Eigen::Index n = p.transformed.size();
    if (p.geodetic) return ecefEnuRotMat(p.geodetic->lat, p.geodetic->lon);
    return CoordMatrix::Identity(n, n);
}

std::string systemOf(const HelmertSystemConfig& c)
{
    if (c.input.stateSize == 2) return "plane coordinates";
    if (c.input.coordSystem == "geod") return "geodetic coordinates, ellipsoid " + c.ellipsoid;
    return "Cartesian coordinates";
}

const char* modelTitle(TransformModel model)
{
    switch (model) {
        case TransformModel::SIMILARITY_3D: return "3D similarity, 7 parameters";
        case TransformModel::CONGRUENT_2D:  return "2D congruent, 3 parameters";
        case TransformModel::SIMILARITY_2D: return "2D similarity, 4 parameters";
        case TransformModel::AFFINE_2D:     break;
    }
    return "2D affine, 6 parameters";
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
    const bool             solid = e.model == TransformModel::SIMILARITY_3D;
    const bool             affine = e.model == TransformModel::AFFINE_2D;
    const auto             dim   = static_cast<std::size_t>(dimensionOf(e.model));
    const auto             parameters = reported(e, frame);
    const auto left = static_cast<std::size_t>(
        std::count_if(e.points.begin(), e.points.end(), [](const auto& r) { return !r.used; }));

    f << std::left << rule << "\n  LOKI HELMERT PROTOCOL\n" << rule << "\n"
      << "  Source           : " << c.source.input.file << ", " << systemOf(c.source) << "\n"
      << "  Target           : " << c.target.input.file << ", " << systemOf(c.target) << "\n"
      << "  Model            : " << modelTitle(e.model) << "\n"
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

    if (e.mirrored) {
        f << "  WARNING          : the points fit much better after a reflection. Two axes are swapped or\n"
          << "                     one has the opposite direction in one of the files.\n";
    }

    f << "\nPARAMETERS\n";
    if (solid) {
        f << "  target = T + (1 + scale) * R * source, "
          << (frame ? "R = Rz(-RZ) * Ry(-RY) * Rx(-RX), coordinate frame convention.\n"
                    : "R = Rz(RZ) * Ry(RY) * Rx(RX), position vector convention.\n")
          << "  The other convention has the opposite signs of all three angles.\n\n  ";
    } else if (affine) {
        f << "  target = T + A * source, A = (A11 A12; A21 A22).\n\n  ";
    } else {
        f << "  target = T + " << (parameters.size() > 3 ? "(1 + scale) * " : "")
          << "(cos R, -sin R; sin R, cos R) * source.\n"
          << "  R turns from the first axis towards the second one.\n\n  ";
    }
    cell(10, "parameter"); cell(22, "value"); cell(18, "sigma"); cell(10, "unit"); f << "value/sigma\n  "
      << std::string(72, '-') << "\n";
    for (const ReportedParameter& p : parameters) {
        f << "  ";
        cell(10, p.name); cell(22, fixed(p.value, p.decimals));
        cell(18, p.sigma > 0.0 ? fixed(p.sigma, p.decimals) : "fixed");
        cell(10, p.unit);
        f << (p.sigma > 0.0 ? fixed(std::abs(p.value) / p.sigma, 1) : "") << "\n";
    }
    if (affine) {
        f << "\n  Meaning of the matrix:\n";
        for (const ReportedParameter& p : affineGeometry(e)) {
            f << "    ";
            cell(16, p.name);
            f << "= " << std::setw(18) << fixed(p.value, p.decimals) << p.unit << ", sigma "
              << fixed(p.sigma, p.decimals) << "\n";
        }
    }
    f << "\n  Shift at the centroid of the points (does not depend on the other parameters):\n";
    const CoordVector cs = sigmas(e.centroidCovariance);
    for (Eigen::Index i = 0; i < cs.size(); ++i) {
        f << "    d" << "XYZ"[i] << " = " << std::setw(18) << fixed(e.centroidShift(i), 5) << "m, sigma "
          << fixed(cs(i), 5) << " m\n";
    }

    f << "\n  Matrix of the transformation:\n";
    const CoordMatrix& m = e.transform.matrix;
    for (Eigen::Index i = 0; i < m.rows(); ++i) {
        f << "    ";
        for (Eigen::Index k = 0; k < m.cols(); ++k) cell(22, fixed(m(i, k), 15));
        f << "\n";
    }

    f << "\n  Correlations:\n    " << std::setw(8) << "";
    for (const ReportedParameter& p : parameters) cell(9, p.name);
    f << "\n";
    for (std::size_t i = 0; i < parameters.size(); ++i) {
        f << "    ";
        cell(8, parameters[i].name);
        for (std::size_t k = 0; k <= i; ++k) cell(9, fixed(correlation(e, parameters, i, k), 3));
        f << "\n";
    }

    f << "\nRESIDUALS OF THE IDENTICAL POINTS\n"
      << "  Target minus transformed source [m]"
      << (result.onEarth ? ", to the east, north and up.\n" : " in the axes of the target.\n")
      << "  Redundancy: share of an error of the point that its residual shows, 0 - 1.\n"
      << "  p-value: chance of such residuals without a gross error, test level "
      << c.significance << ".\n\n  ";
    cell(14, "point");
    const std::array axes = result.onEarth ? std::array{"east", "north", "up"}
                                           : std::array{"dX", "dY", "dZ"};
    for (std::size_t k = 0; k < dim; ++k) cell(12, axes[k]);
    cell(12, "length"); cell(12, "redundancy"); cell(12, "p-value"); f << "test\n  "
      << std::string(98, '-') << "\n";
    for (const HelmertPoint& p : result.points) {
        if (!p.residual) continue;
        const HelmertResidual& r = e.points[*p.residual];
        f << "  ";
        cell(14, p.id + " ");
        for (const double v : CoordVector(localAxes(p) * r.residual)) cell(12, fixed(v, M_DECIMALS));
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
        cell(14, "point");
        for (std::size_t k = 0; k < dim; ++k) cell(18, std::string(1, "XYZ"[k]) + " [m]");
        for (std::size_t k = 0; k < dim; ++k) cell(12, std::string("sigma ") + "XYZ"[k]);
        f << "\n  " << std::string(98, '-') << "\n";
        for (const HelmertPoint& p : result.points) {
            if (p.residual) continue;
            f << "  ";
            cell(14, p.id + " ");
            for (const double v : p.transformed) cell(18, fixed(v, M_DECIMALS));
            for (const double v : sigmas(*p.covariance)) cell(12, fixed(v, M_DECIMALS));
            f << "\n";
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
    const auto             dim   = static_cast<std::size_t>(dimensionOf(e.model));
    {
        const auto               parameters = reported(e, frame);
        std::vector<std::string> names, units;
        std::vector<double>      values, sigma;
        for (const ReportedParameter& p : parameters) {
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
        for (std::size_t k = 0; k < parameters.size(); ++k) {
            std::vector<double> column;
            for (std::size_t i = 0; i < parameters.size(); ++i) {
                column.push_back(correlation(e, parameters, i, k));
            }
            table.add("correlation_" + names[k], column);
        }
        table.add("sigma0", e.sigma0);
        table.add("redundancy", static_cast<double>(e.dof));
        table.addText("model", {m_cfg.helmert.model});
        if (dim == 3) table.addText("rotation_convention", {m_cfg.helmert.rotationConvention});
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
    for (std::size_t k = 0; k < dim; ++k) {
        const auto i = static_cast<Eigen::Index>(k);
        add(std::string(1, "xyz"[k]) + "_m", [i](const HelmertPoint& p) { return p.transformed(i); });
    }
    if (result.onEarth) {
        add("lat_deg", [](const HelmertPoint& p) { return p.geodetic->lat; });
        add("lon_deg", [](const HelmertPoint& p) { return p.geodetic->lon; });
        add("h_m", [](const HelmertPoint& p) { return p.geodetic->h; });
    }
    const auto coordinates = static_cast<Eigen::Index>(dim);
    for (Eigen::Index i = 0; i < coordinates; ++i) {
        for (Eigen::Index k = i; k < coordinates; ++k) {
            add(std::string("cov_") + "xyz"[i] + "xyz"[k] + "_m2", [i, k](const HelmertPoint& p) {
                return p.covariance ? (*p.covariance)(i, k) : NOT_A_NUMBER;
            });
        }
    }
    // Residuals and their standard deviations in the axes of the plots.
    const auto addResiduals = [&](const std::string& axes, auto rotation) {
        for (Eigen::Index k = 0; k < coordinates; ++k) {
            const std::string axis(1, axes[static_cast<std::size_t>(k)]);
            add("residual_" + axis + "_m", [&, k](const HelmertPoint& p) {
                return p.residual ? (rotation(p) * e.points[*p.residual].residual)(k) : NOT_A_NUMBER;
            });
            add("sigma_residual_" + axis + "_m", [&, k](const HelmertPoint& p) {
                if (!p.residual) return NOT_A_NUMBER;
                const CoordMatrix r = rotation(p);
                return sigmas(r * e.points[*p.residual].covariance * r.transpose())(k);
            });
        }
    };
    addResiduals("xyz", [coordinates](const HelmertPoint&) -> CoordMatrix {
        return CoordMatrix::Identity(coordinates, coordinates);
    });
    if (result.onEarth) addResiduals("enu", localAxes);
    add("redundancy", [&](const HelmertPoint& p) {
        return p.residual ? e.points[*p.residual].redundancy : NOT_A_NUMBER;
    });
    add("p_value", [&](const HelmertPoint& p) {
        return p.residual ? e.points[*p.residual].pValue : NOT_A_NUMBER;
    });
    if (dim == 2) table.addText("axes", {m_cfg.helmert.planeAxes});
    table.add("significance", m_cfg.helmert.significance);
    table.add("sigma0", e.sigma0);
    table.write(m_cfg.csvDir / (base + "points.csv"));
}

} // namespace loki::geodesy
