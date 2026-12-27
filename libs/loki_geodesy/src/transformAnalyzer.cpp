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
std::array<std::string, 3> axisNames(InputCoordSystem s, const SystemDefinition& d)
{
    const std::string height = d.heights ? "H " + d.heights->name() + " [m]" : "h [m]";
    switch (s) {
        case InputCoordSystem::GEOD:   return {"Lat [deg]", "Lon [deg]", height};
        case InputCoordSystem::SPHERE: return {"Lat [deg]", "Lon [deg]", "R [m]"};
        case InputCoordSystem::ENU:    return {"E [m]", "N [m]", "U [m]"};
        case InputCoordSystem::UTM:
        case InputCoordSystem::LAEA:
        case InputCoordSystem::LCC:    return {"E [m]", "N [m]", height};
        case InputCoordSystem::JTSK:
            if (d.jtsk->eastNorth()) return {"E [m]", "N [m]", height};
            return {"Y [m]", "X [m]", height};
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

GeodPoint enuOrigin(const TransformConfig& c)
{
    return {c.enuOrigin.lat, c.enuOrigin.lon, c.enuOrigin.h};
}

RefBody refBody(const TransformConfig& c)
{
    return c.refBody == "sphere" ? RefBody::SPHERE : RefBody::ELLIPSOID;
}

/// Projection of a system with the parameters of the config, nothing for other systems.
std::optional<MapProjection> projectionOf(const std::string& system, const TransformConfig& c,
                                          const Ellipsoid& ell)
{
    ProjectionParameters p;
    if (system == "utm") {
        p = utmParameters(c.utm.zone, c.utm.hemisphere == "south");
    } else if (system == "laea") {
        p.type          = ProjectionType::LAMBERT_AZIMUTHAL;
        p.name          = "LAEA";
        p.lat0          = c.laea.lat0;
        p.lon0          = c.laea.lon0;
        p.falseEasting  = c.laea.falseEasting;
        p.falseNorthing = c.laea.falseNorthing;
    } else if (system == "lcc") {
        p.type          = ProjectionType::LAMBERT_CONIC;
        p.name          = "LCC";
        p.lat0          = c.lcc.lat0;
        p.lon0          = c.lcc.lon0;
        p.lat1          = c.lcc.lat1;
        p.lat2          = c.lcc.lat2;
        p.falseEasting  = c.lcc.falseEasting;
        p.falseNorthing = c.lcc.falseNorthing;
    } else {
        return std::nullopt;
    }
    return MapProjection(p, ell);
}

/// Projection and heights of the input or output system.
SystemDefinition definitionOf(const std::string& system, const std::string& height,
                              const TransformConfig& c, const Ellipsoid& ell)
{
    SystemDefinition d;
    d.projection = projectionOf(system, c, ell);
    if (system == "jtsk") {
        d.jtsk.emplace(jtskRealisationFromString(c.jtsk.realisation), c.jtsk.axes == "en");
    }
    if (height != "ellipsoidal") d.heights.emplace(heightReferenceFromString(height));
    return d;
}

/// Change of the frame with the parameters of the config, if there is one.
std::optional<FrameTransform> frameOf(const TransformConfig& c)
{
    if (c.frame.input == "none") return std::nullopt;
    return FrameTransform(referenceFrameFromString(c.frame.input),
                          referenceFrameFromString(c.frame.output), c.frame.epoch,
                          c.frame.outputEpoch);
}

/// "UTM 33N" for a map, otherwise the name of the system.
std::string label(InputCoordSystem system, const SystemDefinition& d)
{
    if (d.jtsk) return d.jtsk->name();
    return d.projection ? d.projection->parameters().name : systemName(system);
}

/// Parameters of a projection for the protocol.
std::string describe(const ProjectionParameters& p)
{
    std::string s = p.name + ": ";
    if (p.type == ProjectionType::LAMBERT_CONIC) {
        s += "parallels " + fixed(p.lat1, 4) + " and " + fixed(p.lat2, 4) + " deg, ";
    }
    if (p.type == ProjectionType::TRANSVERSE_MERCATOR) {
        s += "central meridian " + fixed(p.lon0, 4) + " deg, scale " + fixed(p.k0, 4);
    } else {
        s += "origin " + fixed(p.lat0, 4) + ", " + fixed(p.lon0, 4) + " deg";
    }
    return s + ", false E " + fixed(p.falseEasting, 0) + ", N " + fixed(p.falseNorthing, 0) + " m";
}

double ppm(double scale)
{
    return (scale - 1.0) * 1.0e6;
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

void resolveUtmZone(TransformConfig& cfg, const loki::io::GeodesyLoadResult& points)
{
    if (cfg.outputSystem != "utm" || cfg.utm.zone != 0 || points.positions.empty()) return;
    const Ellipsoid        ell    = makeEllipsoid(cfg.ellipsoid);
    const InputCoordSystem system = inputCoordSystemFromString(cfg.input.coordSystem);
    const CoordConverter   toGeod(system, InputCoordSystem::GEOD, ell, enuOrigin(cfg), refBody(cfg),
                                  definitionOf(cfg.input.coordSystem, cfg.height.input, cfg, ell));
    const Eigen::VectorXd& first = points.positions.front();
    const Eigen::VectorXd  g     =
        toGeod.convert(first, Eigen::MatrixXd::Zero(first.size(), first.size())).position;
    cfg.utm.zone       = utmZone(g(0), g(1));
    cfg.utm.hemisphere = g(0) < 0.0 ? "south" : "north";
    LOKI_INFO("TransformAnalyzer: UTM zone " + std::to_string(cfg.utm.zone) + " "
              + cfg.utm.hemisphere + " of the first point is used for all points.");
}

TransformAnalyzer::TransformAnalyzer(const TransformAppConfig& cfg)
    : m_cfg(cfg)
    , m_ell(makeEllipsoid(cfg.transform.ellipsoid))
    , m_converter(inputCoordSystemFromString(cfg.transform.input.coordSystem),
                  inputCoordSystemFromString(cfg.transform.outputSystem), m_ell,
                  enuOrigin(cfg.transform), refBody(cfg.transform),
                  definitionOf(cfg.transform.input.coordSystem, cfg.transform.height.input,
                               cfg.transform, m_ell),
                  definitionOf(cfg.transform.outputSystem, cfg.transform.height.output,
                               cfg.transform, m_ell),
                  frameOf(cfg.transform))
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

PointDistortion TransformAnalyzer::_distortion(const Eigen::VectorXd& mapPosition) const
{
    const SystemDefinition& map = m_converter.outputDefinition();
    const GeodPoint         g   = m_converter.geodeticOfOutput(mapPosition);
    const double            R   = m_ell.R(g.lat * std::numbers::pi / 180.0);
    if (map.jtsk) return {map.jtsk->distortion(g), map.jtsk->heightFactor(g)};
    return {map.projection->distortion(g.lat, g.lon), R / (R + g.h)};
}

PlanEllipse TransformAnalyzer::_planEllipse(const Eigen::MatrixXd& covarianceM) const
{
    const ErrorEllipse e = errorEllipse(block2(covarianceM));
    const double       k = confidenceScale(m_cfg.transform.confidenceLevel, 2);

    // GEOD and SPHERE start with the northern axis, ENU and maps with the eastern one.
    double azimuth = e.angleRad * RAD2DEG;
    if (!hasAngles(m_converter.output())) azimuth = 90.0 - azimuth;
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
        try {
            if (m_converter.frame()) p.frameShift = m_converter.frameShift(p.inputPosition);
            if (!result.hasAccuracy) {
                p.outputPosition =
                    m_converter.convert(p.inputPosition, Eigen::MatrixXd::Zero(n, n)).position;
                if (isProjected(m_converter.output())) p.distortion = _distortion(p.outputPosition);
                result.points.push_back(std::move(p));
                continue;
            }
            p.inputCovariance = _toPositionUnits(points.covariances[i], p.inputPosition);
            (void)covarianceFactor(p.inputCovariance);      // refuses an invalid matrix

            StateWithCovariance out = m_converter.convert(p.inputPosition, p.inputCovariance);
            p.outputPosition    = std::move(out.position);
            p.outputCovariance  = std::move(out.covariance);
            if (isProjected(m_converter.output())) p.distortion = _distortion(p.outputPosition);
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
              + label(m_converter.input(), m_converter.inputDefinition()) + " to "
              + label(m_converter.output(), m_converter.outputDefinition()));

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
    const auto             names = axisNames(out, m_converter.outputDefinition());

    f << std::left << rule << "\n  LOKI TRANSFORM PROTOCOL\n" << rule << "\n"
      << "  Dataset      : " << dataset << "\n"
      << "  Input system : " << label(in, m_converter.inputDefinition()) << "\n"
      << "  Output system: " << label(out, m_converter.outputDefinition()) << "\n"
      << "  Ellipsoid    : " << c.ellipsoid << "\n";
    if (in == InputCoordSystem::ENU || out == InputCoordSystem::ENU) {
        f << "  ENU origin   : lat " << fixed(c.enuOrigin.lat, DEG_DECIMALS) << " deg, lon "
          << fixed(c.enuOrigin.lon, DEG_DECIMALS) << " deg, "
          << (c.refBody == "sphere" ? "radius " : "h ") << fixed(c.enuOrigin.h, M_DECIMALS)
          << " m (" << c.refBody << ")\n";
    }
    if (const auto& frame = m_converter.frame()) {
        f << "  Frame        : " << referenceFrameName(frame->input()) << " at "
          << fixed(frame->inputEpoch(), 3) << " to " << referenceFrameName(frame->output())
          << " at " << fixed(frame->outputEpoch(), 3) << "\n";
    }
    bool national = false;
    for (const auto* d : {&m_converter.inputDefinition(), &m_converter.outputDefinition()}) {
        if (d->projection) f << "  Projection   : " << describe(d->projection->parameters()) << "\n";
        if (d->jtsk) f << "  S-JTSK       : " << d->jtsk->description() << "\n";
        if (d->heights) f << "  Heights      : " << d->heights->description() << "\n";
        national = national || d->jtsk || d->heights;
    }
    if (national && !m_converter.frame()) {
        f << "  Frame        : none given, the other coordinates are taken as ETRS89 (ETRF2000)\n";
    }
    f << "  Points       : " << result.points.size() << "\n";

    const auto coordinates = [&](const std::string& title, InputCoordSystem system, bool output) {
        f << "\n" << title << "\n\n  " << std::setw(8) << "point";
        for (const std::string& n : axisNames(system, output ? m_converter.outputDefinition()
                                                               : m_converter.inputDefinition())) f << std::setw(COL) << n;
        f << "\n  " << std::string(68, '-') << "\n";
        for (std::size_t i = 0; i < result.points.size(); ++i) {
            const TransformedPoint& p   = result.points[i];
            const Eigen::VectorXd&  pos = output ? p.outputPosition : p.inputPosition;
            f << "  " << std::setw(8) << i + 1;
            writeCoordinates(f, system, pos);
            if (pos.size() > 3) {
                f << "  " << std::setw(8) << (m_converter.frame() ? "per yr" : "per s");
                writeCoordinates(f, system, pos, 3);
            }
        }
    };
    coordinates("INPUT COORDINATES, " + label(in, m_converter.inputDefinition()), in, false);
    coordinates("OUTPUT COORDINATES, " + label(out, m_converter.outputDefinition()), out, true);

    if (m_converter.frame()) {
        f << "\nDIFFERENCE BETWEEN THE FRAMES\n"
          << "  Output minus input coordinates of the same point"
          << (m_converter.frame()->inputEpoch() == m_converter.frame()->outputEpoch()
                  ? ".\n\n  " : ", with its motion between the epochs.\n\n  ")
          << std::setw(8) << "point" << std::setw(COL) << "east [m]" << std::setw(COL)
          << "north [m]" << std::setw(COL) << "up [m]" << "\n  " << std::string(68, '-') << "\n";
        for (std::size_t i = 0; i < result.points.size(); ++i) {
            f << "  " << std::setw(8) << i + 1;
            for (const double v : *result.points[i].frameShift) {
                f << std::setw(COL) << fixed(v, M_DECIMALS);
            }
            f << "\n";
        }
    }

    if (isProjected(out)) {
        f << "\nDISTORTION OF THE MAP\n"
          << "  1 ppm = 1 mm per km. Length: ellipsoid to map, in the directions with the largest\n"
          << "  and the smallest scale. Height: ground to ellipsoid, the same in all directions;\n"
          << "  add it to the length distortion to compare a map with a distance measured in the\n"
          << "  terrain. Convergence: grid north from true north, clockwise positive.\n\n  "
          << std::setw(8) << "point" << std::setw(12) << "max [ppm]" << std::setw(12)
          << "min [ppm]" << std::setw(12) << "area [ppm]" << std::setw(14) << "angle [arcsec]"
          << "  " << std::setw(14) << "height [ppm]" << "convergence [deg]\n  "
          << std::string(91, '-') << "\n";
        for (std::size_t i = 0; i < result.points.size(); ++i) {
            const PointDistortion& d = *result.points[i].distortion;
            f << "  " << std::setw(8) << i + 1
              << std::setw(12) << fixed(ppm(d.projection.scaleMax), 1)
              << std::setw(12) << fixed(ppm(d.projection.scaleMin), 1)
              << std::setw(12) << fixed(ppm(d.projection.areaScale), 1)
              << std::setw(14) << fixed(d.projection.angularDeg / ARCSEC2DEG, 2) << "  "
              << std::setw(14) << fixed(ppm(d.heightFactor), 1)
              << fixed(d.projection.convergenceDeg, 6) << "\n";
        }
    }

    if (result.hasAccuracy) {
        f << "\nACCURACY OF THE OUTPUT COORDINATES\n"
          << "  Covariance propagated with the Jacobian: S_out = J * S_in * J^T.\n";
        if (hasAngles(out)) {
            f << "  [m]: angles as lengths along the meridian and the parallel.\n";
        }
        if (isProjected(out)) {
            f << "  Plane coordinates in metres on the map; the azimuth of an ellipse is from grid north.\n";
        }
        for (std::size_t i = 0; i < result.points.size(); ++i) {
            const TransformedPoint& p     = result.points[i];
            const Eigen::VectorXd   s     = sigmas(p.outputCovariance);
            const Eigen::VectorXd   sm    = sigmas(p.outputCovarianceM);
            const Eigen::Index      n     = s.size();
            f << "\n  Point " << i + 1 << "\n    " << std::setw(16) << "";
            for (Eigen::Index k = 0; k < n; ++k) {
                f << std::setw(14) << names[static_cast<std::size_t>(k % 3)] + (k < 3 ? "" : m_converter.frame() ? "/yr" : "/s");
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
        if (const auto& frame = m_converter.frame()) {
            table.addText("input_frame", {referenceFrameName(frame->input())});
            table.addText("output_frame", {referenceFrameName(frame->output())});
            table.add("input_epoch", frame->inputEpoch());
            table.add("output_epoch", frame->outputEpoch());
        }
        if (isProjected(m_converter.input())) {
            table.addText("input_projection",
                          {label(m_converter.input(), m_converter.inputDefinition())});
        }
        if (isProjected(m_converter.output())) {
            table.addText("output_projection",
                          {label(m_converter.output(), m_converter.outputDefinition())});
        }
        if (const auto& jtsk = m_converter.outputDefinition().jtsk) {
            table.addText("output_axes", {jtsk->eastNorth() ? "en" : "yx"});
        }
        if (const auto& heights = m_converter.outputDefinition().heights) {
            table.addText("output_heights", {heights->name()});
        }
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
        if (result.points.front().frameShift) {
            for (int k = 0; k < 3; ++k) {
                std::vector<double> column;
                for (const TransformedPoint& p : result.points) column.push_back((*p.frameShift)(k));
                table.add(std::string("frame_shift_") + "enu"[k] + "_m", column);
            }
        }
        if (result.points.front().distortion) {
            const auto add = [&](const std::string& name, auto value) {
                std::vector<double> column;
                for (const TransformedPoint& p : result.points) column.push_back(value(*p.distortion));
                table.add(name, column);
            };
            using D = PointDistortion;
            add("scale_max", [](const D& d) { return d.projection.scaleMax; });
            add("scale_min", [](const D& d) { return d.projection.scaleMin; });
            add("area_scale", [](const D& d) { return d.projection.areaScale; });
            add("angular_distortion_deg", [](const D& d) { return d.projection.angularDeg; });
            add("convergence_deg", [](const D& d) { return d.projection.convergenceDeg; });
            add("height_factor", [](const D& d) { return d.heightFactor; });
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
