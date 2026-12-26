#include <loki/geodesy/transformAnalyzer.hpp>

#include <loki/core/exceptions.hpp>
#include <loki/core/logger.hpp>
#include <loki/io/csvTable.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <fstream>
#include <iomanip>
#include <numbers>
#include <sstream>

using namespace loki;
using namespace loki::math;

namespace loki::geodesy {

namespace {

constexpr double RAD2DEG       = 180.0 / std::numbers::pi;
constexpr double ARCSEC2DEG    = 1.0 / 3600.0;
constexpr double MIN_PARALLEL  = 1.0;    // [m/deg]; below this the point is at a pole
constexpr int    COL           = 20;
constexpr int    DEG_DECIMALS  = 10;     // 0.01 mm on the Earth surface
constexpr int    M_DECIMALS    = 4;

bool hasAngles(InputCoordSystem s) noexcept
{
    return s == InputCoordSystem::GEOD || s == InputCoordSystem::SPHERE;
}

/// Names of the coordinates with units, e.g. "Lat [deg]".
std::array<std::string, 3> axisNames(InputCoordSystem s)
{
    switch (s) {
        case InputCoordSystem::GEOD:   return {"Lat [deg]", "Lon [deg]", "h [m]"};
        case InputCoordSystem::SPHERE: return {"Lat [deg]", "Lon [deg]", "R [m]"};
        case InputCoordSystem::ENU:    return {"E [m]", "N [m]", "U [m]"};
        case InputCoordSystem::ECEF:   break;
    }
    return {"X [m]", "Y [m]", "Z [m]"};
}

std::string fixed(double v, int decimals)
{
    std::ostringstream o;
    o << std::fixed << std::setprecision(decimals) << v;
    return o.str();
}

std::string scientific(double v)
{
    std::ostringstream o;
    o << std::scientific << std::setprecision(4) << v;
    return o.str();
}

/// The three positions with decimals that suit degrees and metres.
void writeCoordinates(std::ostream& f, InputCoordSystem s, const Eigen::VectorXd& p,
                      Eigen::Index first = 0)
{
    for (Eigen::Index i = 0; i < 3; ++i) {
        f << std::setw(COL)
          << fixed(p(first + i), hasAngles(s) && i < 2 ? DEG_DECIMALS : M_DECIMALS);
    }
    f << "\n";
}

Eigen::VectorXd sigmas(const Eigen::MatrixXd& covariance)
{
    return covariance.diagonal().cwiseMax(0.0).cwiseSqrt();
}

Eigen::Matrix2d block2(const Eigen::MatrixXd& m)
{
    return m.topLeftCorner<2, 2>();
}

} // namespace

TransformAnalyzer::TransformAnalyzer(const TransformAppConfig& cfg)
    : m_cfg(cfg)
    , m_ell(makeEllipsoid(cfg.transform.ellipsoid))
    , m_converter(inputCoordSystemFromString(cfg.transform.input.coordSystem),
                  inputCoordSystemFromString(cfg.transform.outputSystem), m_ell,
                  GeodPoint{cfg.transform.enuOrigin.lat, cfg.transform.enuOrigin.lon,
                            cfg.transform.enuOrigin.h},
                  cfg.transform.refBody == "sphere" ? RefBody::SPHERE : RefBody::ELLIPSOID)
{}

// -----------------------------------------------------------------------------
//  Computation
// -----------------------------------------------------------------------------

Eigen::MatrixXd TransformAnalyzer::_toPositionUnits(const Eigen::MatrixXd& covariance,
                                                    const Eigen::VectorXd& position) const
{
    const TransformConfig& c = m_cfg.transform;
    const double length = c.lengthUnit == "mm" ? 1.0e-3 : c.lengthUnit == "cm" ? 1.0e-2 : 1.0;

    Eigen::Vector3d unit = Eigen::Vector3d::Constant(length);
    if (hasAngles(m_converter.input())) {
        if (c.angleUnit == "length") {
            const Eigen::Vector3d metres = metresPerUnit(m_converter.input(), position, m_ell);
            if (metres(1) < MIN_PARALLEL) {
                throw DataException("angle_unit \"length\" cannot be used at a pole: "
                                    "the longitude has no length there.");
            }
            unit(0) /= metres(0);
            unit(1) /= metres(1);
        } else {
            unit(0) = unit(1) = c.angleUnit == "arcsec" ? ARCSEC2DEG : 1.0;
        }
    }
    const Eigen::VectorXd d = unit.replicate(position.size() / 3, 1);
    return d.asDiagonal() * covariance * d.asDiagonal();
}

PlanEllipse TransformAnalyzer::_planEllipse(const Eigen::MatrixXd& covarianceM) const
{
    const ErrorEllipse e = errorEllipse(block2(covarianceM));
    const double       k = confidenceScale(m_cfg.transform.confidenceLevel, 2);

    // GEOD and SPHERE start with the northern axis, ENU with the eastern one.
    double azimuth = e.angleRad * RAD2DEG;
    if (m_converter.output() == InputCoordSystem::ENU) azimuth = 90.0 - azimuth;
    azimuth = std::fmod(azimuth + 360.0, 180.0);
    return {k * e.a, k * e.b, azimuth};
}

bool TransformAnalyzer::_passed(const PropagationCheck& check) const noexcept
{
    return std::min(check.covariancePValue, check.shiftPValue) >= m_cfg.transform.mcSignificance;
}

TransformResult TransformAnalyzer::convert(const loki::io::GeodesyLoadResult& points) const
{
    TransformResult result;
    result.hasAccuracy = !points.covariances.empty();
    result.points.reserve(points.positions.size());

    for (std::size_t i = 0; i < points.positions.size(); ++i) {
        TransformedPoint p;
        p.inputPosition = points.positions[i];
        const Eigen::Index n = p.inputPosition.size();
        if (!result.hasAccuracy) {
            p.outputPosition =
                m_converter.convert(p.inputPosition, Eigen::MatrixXd::Zero(n, n)).position;
            result.points.push_back(std::move(p));
            continue;
        }
        try {
            p.inputCovariance = _toPositionUnits(points.covariances[i], p.inputPosition);
            (void)covarianceFactor(p.inputCovariance);      // refuses an invalid matrix

            StateWithCovariance out = m_converter.convert(p.inputPosition, p.inputCovariance);
            p.outputPosition    = std::move(out.position);
            p.outputCovariance  = std::move(out.covariance);
            p.outputCovarianceM = covarianceInMetres(p.outputCovariance, m_converter.output(),
                                                     p.outputPosition, m_ell);
            if (m_converter.output() != InputCoordSystem::ECEF) {
                p.ellipse = _planEllipse(p.outputCovarianceM);
            }
            if (i < static_cast<std::size_t>(m_cfg.transform.mcPoints)) {
                p.check = checkPropagation(m_converter, p.inputPosition, p.inputCovariance, m_ell,
                                           {m_cfg.transform.mcSamples, m_cfg.transform.mcSeed,
                                            static_cast<std::uint32_t>(i)});
                if (!_passed(*p.check)) ++result.checksFailed;
            }
        } catch (const DataException& ex) {
            throw DataException("Point " + std::to_string(i + 1) + ": " + ex.what());
        }
        result.points.push_back(std::move(p));
    }
    return result;
}

TransformResult TransformAnalyzer::run(const loki::io::GeodesyLoadResult& points) const
{
    LOKI_INFO("TransformAnalyzer: " + std::to_string(points.positions.size()) + " points, "
              + systemName(m_converter.input()) + " to " + systemName(m_converter.output()));

    TransformResult result = convert(points);
    if (!result.hasAccuracy) {
        LOKI_INFO("TransformAnalyzer: the file has no accuracy columns, only coordinates are "
                  "converted.");
    }
    if (result.checksFailed > 0) {
        LOKI_WARNING("TransformAnalyzer: the propagated accuracy of "
                     + std::to_string(result.checksFailed)
                     + " point(s) differs from the simulation. The errors are too large for the "
                       "linearised formulas; check length_unit and angle_unit.");
    }
    const std::string dataset = points.filePath.stem().string();
    _writeProtocol(result, dataset);
    _writeCsv(result, dataset);
    return result;
}

// -----------------------------------------------------------------------------
//  Protocol
// -----------------------------------------------------------------------------

void TransformAnalyzer::_writeProtocol(const TransformResult& result,
                                       const std::string&     dataset) const
{
    std::filesystem::create_directories(m_cfg.protocolsDir);
    const std::filesystem::path path =
        m_cfg.protocolsDir / ("transform_" + dataset + "_protocol.txt");
    std::ofstream f(path);
    if (!f.is_open()) throw IoException("TransformAnalyzer: cannot write " + path.string());

    const TransformConfig& c     = m_cfg.transform;
    const std::string      rule(80, '=');
    const auto             in    = m_converter.input();
    const auto             out   = m_converter.output();
    const auto             names = axisNames(out);

    f << std::left << rule << "\n  LOKI TRANSFORM PROTOCOL\n" << rule << "\n"
      << "  Dataset      : " << dataset << "\n"
      << "  Input system : " << systemName(in) << "\n"
      << "  Output system: " << systemName(out) << "\n"
      << "  Ellipsoid    : " << c.ellipsoid << "\n";
    if (in == InputCoordSystem::ENU || out == InputCoordSystem::ENU) {
        f << "  ENU origin   : lat " << fixed(c.enuOrigin.lat, DEG_DECIMALS) << " deg, lon "
          << fixed(c.enuOrigin.lon, DEG_DECIMALS) << " deg, "
          << (c.refBody == "sphere" ? "radius " : "h ") << fixed(c.enuOrigin.h, M_DECIMALS)
          << " m (" << c.refBody << ")\n";
    }
    f << "  Points       : " << result.points.size() << "\n";

    const auto coordinates = [&](const std::string& title, InputCoordSystem system, bool output) {
        f << "\n" << title << "\n\n  " << std::setw(8) << "point";
        for (const std::string& n : axisNames(system)) f << std::setw(COL) << n;
        f << "\n  " << std::string(68, '-') << "\n";
        for (std::size_t i = 0; i < result.points.size(); ++i) {
            const TransformedPoint& p   = result.points[i];
            const Eigen::VectorXd&  pos = output ? p.outputPosition : p.inputPosition;
            f << "  " << std::setw(8) << i + 1;
            writeCoordinates(f, system, pos);
            if (pos.size() > 3) {
                f << "  " << std::setw(8) << "  per s";
                writeCoordinates(f, system, pos, 3);
            }
        }
    };
    coordinates("INPUT COORDINATES, " + systemName(in), in, false);
    coordinates("OUTPUT COORDINATES, " + systemName(out), out, true);

    if (result.hasAccuracy) {
        f << "\nACCURACY OF THE OUTPUT COORDINATES\n"
          << "  Covariance propagated with the Jacobian: S_out = J * S_in * J^T.\n";
        if (hasAngles(out)) {
            f << "  [m]: angles as lengths along the meridian and the parallel.\n";
        }
        for (std::size_t i = 0; i < result.points.size(); ++i) {
            const TransformedPoint& p     = result.points[i];
            const Eigen::VectorXd   s     = sigmas(p.outputCovariance);
            const Eigen::VectorXd   sm    = sigmas(p.outputCovarianceM);
            const Eigen::Index      n     = s.size();
            f << "\n  Point " << i + 1 << "\n    " << std::setw(16) << "";
            for (Eigen::Index k = 0; k < n; ++k) {
                f << std::setw(14) << names[static_cast<std::size_t>(k % 3)] + (k < 3 ? "" : "/s");
            }
            f << "\n    " << std::setw(16) << "sigma";
            for (Eigen::Index k = 0; k < n; ++k) f << std::setw(14) << scientific(s(k));
            if (hasAngles(out)) {
                f << "\n    " << std::setw(16) << "sigma [m]";
                for (Eigen::Index k = 0; k < n; ++k) f << std::setw(14) << scientific(sm(k));
            }
            for (Eigen::Index r = 0; r < n; ++r) {
                f << "\n    " << std::setw(16) << (r == 0 ? "covariance" : "");
                for (Eigen::Index k = 0; k < n; ++k) {
                    f << std::setw(14) << scientific(p.outputCovariance(r, k));
                }
            }
            f << "\n";
            if (p.ellipse) {
                f << "    error ellipse " << fixed(100.0 * c.confidenceLevel, 1) << " %: a = "
                  << scientific(p.ellipse->a) << " m, b = " << scientific(p.ellipse->b)
                  << " m, azimuth of a = " << fixed(p.ellipse->azimuthDeg, 2) << " deg\n";
            }
            if (p.check) {
                const Eigen::VectorXd mc = sigmas(p.check->covariance);
                f << "    " << std::setw(16) << "simulated [m]";
                for (Eigen::Index k = 0; k < n; ++k) f << std::setw(14) << scientific(mc(k));
                f << "\n    simulation " << (_passed(*p.check) ? "AGREES" : "DIFFERS")
                  << ": p-value of the covariance " << fixed(p.check->covariancePValue, 4)
                  << ", of the mean " << fixed(p.check->shiftPValue, 4) << "\n";
            }
        }
        const std::size_t simulated =
            std::min(result.points.size(), static_cast<std::size_t>(c.mcPoints));
        f << "\nMONTE CARLO CHECK\n"
          << "  Simulated points  : " << simulated << " of " << result.points.size() << "\n"
          << "  Samples per point : " << c.mcSamples << ", seed " << c.mcSeed << "\n"
          << "  Significance level: " << c.mcSignificance << "\n"
          << "  Points that differ: " << result.checksFailed << "\n"
          << "  The check tells if the linearised formulas are good enough for errors of this\n"
          << "  size. It says nothing about the real accuracy of the measurement.\n";
    }
    f << "\n" << rule << "\n";
    LOKI_INFO("TransformAnalyzer: protocol written to " + path.string());
}

// -----------------------------------------------------------------------------
//  CSV
// -----------------------------------------------------------------------------

void TransformAnalyzer::_writeCsv(const TransformResult& result, const std::string& dataset) const
{
    const std::string base = "transform_" + dataset + "_";
    const auto addSystems = [&](loki::io::CsvTable& table) {
        table.addText("input_system", {systemName(m_converter.input())});
        table.addText("output_system", {systemName(m_converter.output())});
    };
    if (result.points.empty()) return;
    const Eigen::Index n = result.points.front().inputPosition.size();

    // One column for each coordinate, its values taken from every point.
    const auto addColumns = [&](loki::io::CsvTable& table, const std::string& prefix, auto value) {
        for (Eigen::Index k = 0; k < n; ++k) {
            std::vector<double> column;
            for (const TransformedPoint& p : result.points) column.push_back(value(p)(k));
            table.add(prefix + std::to_string(k + 1), column);
        }
    };
    {
        std::vector<double> id;
        for (std::size_t i = 0; i < result.points.size(); ++i) {
            id.push_back(static_cast<double>(i + 1));
        }
        loki::io::CsvTable table;
        table.add("point", id);
        addColumns(table, "in_", [](const TransformedPoint& p) { return p.inputPosition; });
        addColumns(table, "out_", [](const TransformedPoint& p) { return p.outputPosition; });
        if (result.hasAccuracy) {
            addColumns(table, "sigma_out_",
                       [](const TransformedPoint& p) { return sigmas(p.outputCovariance); });
            addColumns(table, "sigma_m_",
                       [](const TransformedPoint& p) { return sigmas(p.outputCovarianceM); });
        }
        if (result.points.front().ellipse) {
            std::vector<double> a, b, azimuth;
            for (const TransformedPoint& p : result.points) {
                a.push_back(p.ellipse->a);
                b.push_back(p.ellipse->b);
                azimuth.push_back(p.ellipse->azimuthDeg);
            }
            table.add("ellipse_a_m", a);
            table.add("ellipse_b_m", b);
            table.add("ellipse_azimuth_deg", azimuth);
            table.add("confidence", m_cfg.transform.confidenceLevel);
        }
        addSystems(table);
        table.write(m_cfg.csvDir / (base + "points.csv"));
    }

    // Samples of all simulated points below each other, then the propagated covariances.
    std::vector<double> point, covPoint, covRow, covCol, cov;
    std::vector<std::vector<double>> samples(static_cast<std::size_t>(n));
    for (std::size_t i = 0; i < result.points.size(); ++i) {
        const TransformedPoint& p = result.points[i];
        if (!p.check) continue;
        const double id = static_cast<double>(i + 1);
        for (Eigen::Index s = 0; s < p.check->samples.cols(); ++s) {
            point.push_back(id);
            for (Eigen::Index k = 0; k < n; ++k) {
                samples[static_cast<std::size_t>(k)].push_back(p.check->samples(k, s));
            }
        }
        for (Eigen::Index r = 0; r < n; ++r) {
            for (Eigen::Index k = 0; k < n; ++k) {
                covPoint.push_back(id);
                covRow.push_back(static_cast<double>(r + 1));
                covCol.push_back(static_cast<double>(k + 1));
                cov.push_back(p.outputCovarianceM(r, k));
            }
        }
    }
    if (point.empty()) return;
    loki::io::CsvTable table;
    table.add("point", point);
    for (std::size_t k = 0; k < samples.size(); ++k) {
        table.add("sample_m_" + std::to_string(k + 1), samples[k]);
    }
    table.add("cov_point", covPoint);
    table.add("cov_row", covRow);
    table.add("cov_col", covCol);
    table.add("cov_m2", cov);
    table.add("confidence", m_cfg.transform.confidenceLevel);
    addSystems(table);
    table.write(m_cfg.csvDir / (base + "covariance.csv"));
}

} // namespace loki::geodesy
