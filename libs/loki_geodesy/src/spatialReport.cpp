/**
 * @file spatialReport.cpp
 * @brief Protocol and CSV files of SpatialAnalyzer.
 */
#include <loki/geodesy/spatialAnalyzer.hpp>

#include "networkReportTools.hpp"
#include "planEllipse.hpp"

#include <loki/core/exceptions.hpp>
#include <loki/core/logger.hpp>
#include <loki/math/ellipsoid.hpp>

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

constexpr double NOT_A_NUMBER    = std::numeric_limits<double>::quiet_NaN();
constexpr double RAD2DEG         = 180.0 / std::numbers::pi;
constexpr int    DEGREE_DECIMALS = 9;

const char* typeName(SpatialObservationType t)
{
    switch (t) {
        case SpatialObservationType::DISTANCE:  return "distance";
        case SpatialObservationType::DIRECTION: return "direction";
        case SpatialObservationType::ANGLE:     return "angle";
        case SpatialObservationType::AZIMUTH:   return "azimuth";
        case SpatialObservationType::ZENITH:    return "zenith";
        case SpatialObservationType::HEIGHT:    return "height";
        case SpatialObservationType::VECTOR:    break;
    }
    return "vector";
}

bool isLength(SpatialObservationType t)
{
    return t == SpatialObservationType::DISTANCE || t == SpatialObservationType::HEIGHT
           || t == SpatialObservationType::VECTOR;
}

/// Semi-axis of a confidence ellipsoid; the end above the horizon.
struct SemiAxis {
    double length{NOT_A_NUMBER};
    double azimuthRad{NOT_A_NUMBER};
    double elevationRad{NOT_A_NUMBER};
};

/// Results in the horizon of every point.
struct LocalResults {
    std::vector<GeodPoint>               geodetic;
    std::vector<Eigen::Matrix3d>         horizon;
    Eigen::MatrixXd                      covariance;     ///< E, N, U of all points [m^2].
    std::vector<std::array<SemiAxis, 3>> ellipsoids;
    std::vector<PlanEllipse>             ellipses;       ///< In the horizontal plane.

    [[nodiscard]] Eigen::Matrix3d block(std::size_t p) const
    {
        return covariance.block<3, 3>(static_cast<Eigen::Index>(3 * p), static_cast<Eigen::Index>(3 * p));
    }
    [[nodiscard]] double sigma(std::size_t p, Eigen::Index axis) const
    {
        return std::sqrt(std::max(0.0, block(p)(axis, axis)));
    }
    [[nodiscard]] bool hasAccuracy(std::size_t p) const { return block(p).trace() > 0.0; }
};

std::array<SemiAxis, 3> ellipsoidOf(const Eigen::Matrix3d& covariance, double confidence)
{
    std::array<SemiAxis, 3> out;
    if (!(covariance.trace() > 0.0)) return out;
    const Eigen::SelfAdjointEigenSolver<Eigen::Matrix3d> eigen(covariance);
    const double k = loki::math::confidenceScale(confidence, 3);
    for (Eigen::Index i = 0; i < 3; ++i) {
        Eigen::Vector3d v = eigen.eigenvectors().col(2 - i);
        if (v.z() < 0.0) v = -v;
        double azimuth = std::atan2(v.x(), v.y());
        if (azimuth < 0.0) azimuth += 2.0 * std::numbers::pi;
        out[static_cast<std::size_t>(i)] = {k * std::sqrt(std::max(0.0, eigen.eigenvalues()(2 - i))),
                                            azimuth, std::asin(std::min(1.0, v.z()))};
    }
    return out;
}

LocalResults localResults(const SpatialEstimate& e, double confidence)
{
    LocalResults                out;
    const loki::math::Ellipsoid ell = loki::math::makeEllipsoid("GRS80");
    const Eigen::Index          n   = e.covariance.rows();
    Eigen::MatrixXd             turn = Eigen::MatrixXd::Zero(n, n);
    for (std::size_t p = 0; p < e.positions.size(); ++p) {
        const Eigen::Vector3d& x = e.positions[p];
        const auto             i = static_cast<Eigen::Index>(3 * p);
        out.geodetic.push_back(ecef2geod({x.x(), x.y(), x.z()}, ell));
        out.horizon.push_back(ecefEnuRotMat(out.geodetic.back().lat, out.geodetic.back().lon));
        turn.block<3, 3>(i, i) = out.horizon.back();
    }
    out.covariance = turn * e.covariance * turn.transpose();
    out.covariance = (0.5 * (out.covariance + out.covariance.transpose())).eval();
    for (std::size_t p = 0; p < e.positions.size(); ++p) {
        out.ellipsoids.push_back(ellipsoidOf(out.block(p), confidence));
        out.ellipses.push_back(planEllipse(out.block(p).topLeftCorner<2, 2>(), confidence));
    }
    return out;
}

/// Names, values and accuracies of the measurements for the tables.
struct Measurements {
    std::vector<MeasurementText> texts;
    std::vector<Eigen::Vector3d> values;
    std::vector<Eigen::Vector3d> sigmas;
};

Measurements measurementsOf(const SpatialData& data, const SpatialEstimate& e)
{
    Measurements                     out;
    const std::array<std::string, 3> axis = data.frame.vectorNames();
    for (std::size_t i = 0; i < data.observations.size(); ++i) {
        const SpatialObservation& o = data.observations[i];
        const SpatialResidual&    r = e.observations[i];
        out.texts.push_back({typeName(o.type), data.points[o.station].id, data.points[o.target].id,
                             o.type == SpatialObservationType::ANGLE ? data.points[o.secondTarget].id : "",
                             isLength(o.type), {axis[0], axis[1], axis[2]},
                             r.influence > 0.0 ? data.points[r.influencePoint].id : "-"});
        out.values.push_back(o.value);
        out.sigmas.push_back(o.covariance.diagonal().cwiseSqrt());
    }
    return out;
}

UnknownCoordinates unknownOf(const SpatialData& data, const LocalResults& local)
{
    std::vector<std::string> ids;
    for (const SpatialPoint& p : data.points) ids.push_back(p.id);
    return unknownCoordinates<3>(ids, local.covariance, {"E", "N", "U"});
}

/// Shift of a free point from its given coordinates to the east, north and up.
Eigen::Vector3d shiftOf(const SpatialEstimate& e, const LocalResults& local, std::size_t p)
{
    return local.horizon[p] * (e.positions[p] - e.approximate[p]);
}

} // namespace

// -----------------------------------------------------------------------------
//  Protocol
// -----------------------------------------------------------------------------

void SpatialAnalyzer::_writeProtocol(const SpatialData& data, const SpatialEstimate& e,
                                     const std::string& dataset) const
{
    std::filesystem::create_directories(m_cfg.protocolsDir);
    const std::filesystem::path path = m_cfg.protocolsDir / ("network_" + dataset + "_protocol.txt");
    std::ofstream f(path);
    if (!f.is_open()) throw IoException("SpatialAnalyzer: cannot write " + path.string());

    const NetworkConfig&             c     = m_cfg.network;
    const SpatialNetworkConfig&      s     = c.spatial;
    const bool                       free  = s.datum == "free";
    const bool                       isPlan = c.isPlan();
    const std::array<std::string, 3> axis  = data.frame.names();
    const AngleUnit                  unit  = angleUnit(s.angleUnit);
    const LocalResults               local = localResults(e, s.confidenceLevel);
    const std::string                rule(120, '=');
    const std::string                line(118, '-');
    const auto cell  = [&f](int width, const std::string& text) { f << std::setw(width) << text; };
    const auto count = [&](NetworkPointRole role) {
        return std::count_if(data.points.begin(), data.points.end(),
                             [role](const SpatialPoint& p) { return p.role == role; });
    };
    const auto ofType = [&](SpatialObservationType t) {
        return std::count_if(data.observations.begin(), data.observations.end(),
                             [t](const SpatialObservation& o) { return o.type == t; });
    };
    const auto left = std::count_if(e.observations.begin(), e.observations.end(),
                                    [](const SpatialResidual& r) { return !r.used; });

    f << std::left << rule << "\n  LOKI NETWORK PROTOCOL: "
      << (isPlan ? "PLAN OF A NETWORK IN SPACE" : "NETWORK IN SPACE") << "\n" << rule << "\n"
      << "  Points           : " << c.points.file << "\n"
      << "  Coordinates      : " << data.frame.description() << "\n"
      << "  Measurements     : " << c.observations.file << ", " << data.observations.size()
      << (isPlan ? "" : ", left out " + std::to_string(left)) << "\n                     "
      << ofType(SpatialObservationType::DISTANCE) << " slope distances, "
      << ofType(SpatialObservationType::ZENITH) << " zenith angles, "
      << ofType(SpatialObservationType::DIRECTION) << " directions, "
      << ofType(SpatialObservationType::ANGLE) << " angles,\n                     "
      << ofType(SpatialObservationType::AZIMUTH) << " azimuths, "
      << ofType(SpatialObservationType::HEIGHT) << " height differences, "
      << ofType(SpatialObservationType::VECTOR) << " vectors\n";
    if (free) {
        f << "  Datum            : free network, the nearest one to the given coordinates of all "
          << data.points.size() << " points\n"
          << "  Not measured     : " << e.defect
          << " of 6 (three shifts, three rotations) are only from the given coordinates\n";
    } else {
        f << "  Known points     : " << count(NetworkPointRole::FIXED) << " fixed, "
          << count(NetworkPointRole::WEIGHTED) << " with an accuracy\n"
          << "  New points       : " << count(NetworkPointRole::NEW) << "\n";
    }
    writeSummary(f, e, c, s.estimateScale, "slope distance");
    f << "  Refraction       : coefficient " << fixed(e.refraction, 4);
    if (s.estimateRefraction) f << (isPlan ? " expected, sigma " : " from the measurements, sigma ")
                                << fixed(e.sigmaRefraction, 4);
    f << "\n";
    if (!data.unused.empty()) {
        f << "  Not used         : " << data.unused.size() << " point(s) without measurements\n";
    }

    const int decimals = data.frame.isAngular() ? DEGREE_DECIMALS : M_DECIMALS;
    f << (isPlan ? "\nEXPECTED ACCURACY OF THE COORDINATES\n" : "\nADJUSTED COORDINATES\n")
      << "  Standard deviations to the east, north and up in the horizon of the point.\n\n  ";
    cell(14, "point");
    for (std::size_t k = 0; k < 3; ++k) {
        cell(17, axis[k] + (data.frame.isAngular() && k < 2 ? " [deg]" : " [m]"));
    }
    cell(10, "sE [mm]"); cell(10, "sN [mm]"); cell(10, "sU [mm]");
    f << "note\n  " << line << "\n";
    for (std::size_t p = 0; p < data.points.size(); ++p) {
        const SpatialPoint&   point = data.points[p];
        const Eigen::Vector3d x     = data.frame.fromEcef(e.positions[p]);
        f << "  ";
        cell(14, point.id + " ");
        cell(17, fixed(x.x(), decimals));
        cell(17, fixed(x.y(), decimals));
        cell(17, fixed(x.z(), M_DECIMALS));
        for (Eigen::Index k = 0; k < 3; ++k) cell(10, local.hasAccuracy(p) ? mm(local.sigma(p, k)) : "-");
        const auto triple = [](const Eigen::Vector3d& v) { return mm(v.x()) + ", " + mm(v.y()) + ", " + mm(v.z()); };
        if (isPlan) {
            f << roleName(point.role, free);
        } else if (free) {
            if (point.position) f << "shift " << triple(shiftOf(e, local, p)) << " mm";
        } else if (e.known[p]) {
            f << "corr. " << triple(e.known[p]->correction) << " mm, " << verdictWithGroup(*e.known[p]);
        } else if (point.role == NetworkPointRole::FIXED) {
            f << "fixed";
        }
        f << "\n";
    }

    f << "\nERROR ELLIPSOIDS\n"
      << "  Contain the point with a probability of " << fixed(100.0 * s.confidenceLevel, 1)
      << " %. Semi-axes in mm, their azimuth from the north and elevation above the horizon in "
      << unit.name << ".\n  Last columns: ellipse of the horizontal position with the same probability.\n\n  ";
    cell(14, "point");
    for (const char* name : {"a", "b", "c"}) {
        cell(9, name); cell(8, "azimuth"); cell(9, "elev.");
    }
    cell(9, "ell. a"); cell(9, "ell. b");
    f << "azimuth\n  " << line << "\n";
    for (std::size_t p = 0; p < data.points.size(); ++p) {
        if (!local.hasAccuracy(p)) continue;
        f << "  ";
        cell(14, data.points[p].id + " ");
        for (const SemiAxis& a : local.ellipsoids[p]) {
            cell(9, mm(a.length));
            cell(8, fixed(a.azimuthRad * unit.perRadian, 1));
            cell(9, fixed(a.elevationRad * unit.perRadian, 1));
        }
        const PlanEllipse& h = local.ellipses[p];
        cell(9, mm(h.a)); cell(9, mm(h.b));
        f << fixed(h.azimuthRad * unit.perRadian, 1) << "\n";
    }

    const Measurements m = measurementsOf(data, e);
    if (isPlan) {
        writePlanTable<3>(f, m.texts, m.values, m.sigmas, e.observations, unit, c.significance, s.power);
    } else {
        writeMeasurementTable<3>(f, m.texts, m.values, e.observations, unit, c.significance, s.power);
        writeOrientations(f, data.sets, e, unit);
    }
    writeCovariance(f, unknownOf(data, local), local.covariance, "network_" + dataset + "_covariance.csv");
    f << "\n" << rule << "\n";
    LOKI_INFO("SpatialAnalyzer: protocol written to " + path.string());
}

// -----------------------------------------------------------------------------
//  CSV
// -----------------------------------------------------------------------------

void SpatialAnalyzer::_writeCsv(const SpatialData& data, const SpatialEstimate& e,
                                const std::string& dataset) const
{
    const NetworkConfig&        c       = m_cfg.network;
    const SpatialNetworkConfig& s       = c.spatial;
    const bool                  free    = s.datum == "free";
    const bool                  isLocal = s.coordinates == "local";
    const LocalResults          local   = localResults(e, s.confidenceLevel);
    const std::string           base    = "network_" + dataset + "_";

    std::vector<std::string>     id, role, test;
    std::vector<Eigen::Vector3d> coordinates, plan;
    Eigen::Vector3d              centre = Eigen::Vector3d::Zero();
    for (const Eigen::Vector3d& x : e.positions) centre += x / static_cast<double>(e.positions.size());
    const GeodPoint       g    = ecef2geod({centre.x(), centre.y(), centre.z()},
                                           loki::math::makeEllipsoid("GRS80"));
    const Eigen::Matrix3d view = ecefEnuRotMat(g.lat, g.lon);
    for (std::size_t p = 0; p < data.points.size(); ++p) {
        id.push_back(data.points[p].id);
        role.emplace_back(roleName(data.points[p].role, free));
        test.emplace_back(e.known[p] && !c.isPlan() ? verdict(*e.known[p]) : "-");
        coordinates.push_back(data.frame.fromEcef(e.positions[p]));
        // The map has the north of the ellipses; that of a projection is turned.
        plan.push_back(isLocal ? coordinates.back() : Eigen::Vector3d(view * (e.positions[p] - centre)));
    }
    loki::io::CsvTable t;
    t.addText("point", id);
    t.addText("role", role);
    const auto add = [&](const std::string& name, auto value) {
        std::vector<double> column;
        for (std::size_t p = 0; p < data.points.size(); ++p) column.push_back(value(p));
        t.add(name, column);
    };
    const std::array<std::string, 3> order{"1", "2", "3"};
    const std::array<std::string, 3> enu{"east", "north", "up"};
    add("x_m", [&](std::size_t p) { return plan[p].x(); });
    add("y_m", [&](std::size_t p) { return plan[p].y(); });
    for (std::size_t k = 0; k < 3; ++k) {
        add("coordinate_" + order[k],
            [&](std::size_t p) { return coordinates[p](static_cast<Eigen::Index>(k)); });
    }
    if (!isLocal) {
        add("ecef_x_m", [&](std::size_t p) { return e.positions[p].x(); });
        add("ecef_y_m", [&](std::size_t p) { return e.positions[p].y(); });
        add("ecef_z_m", [&](std::size_t p) { return e.positions[p].z(); });
        add("lat_deg", [&](std::size_t p) { return local.geodetic[p].lat; });
        add("lon_deg", [&](std::size_t p) { return local.geodetic[p].lon; });
        add("h_m", [&](std::size_t p) { return local.geodetic[p].h; });
    }
    for (std::size_t k = 0; k < 3; ++k) {
        add("sigma_" + enu[k] + "_m",
            [&](std::size_t p) { return local.sigma(p, static_cast<Eigen::Index>(k)); });
    }
    add("ellipse_a_m", [&](std::size_t p) { return local.ellipses[p].a; });
    add("ellipse_b_m", [&](std::size_t p) { return local.ellipses[p].b; });
    add("ellipse_azimuth_deg", [&](std::size_t p) { return local.ellipses[p].azimuthRad * RAD2DEG; });
    for (std::size_t k = 0; k < 3; ++k) {
        const std::string name = "ellipsoid_" + order[k];
        add(name + "_m", [&](std::size_t p) { return local.ellipsoids[p][k].length; });
        add(name + "_azimuth_deg", [&](std::size_t p) { return local.ellipsoids[p][k].azimuthRad * RAD2DEG; });
        add(name + "_elevation_deg",
            [&](std::size_t p) { return local.ellipsoids[p][k].elevationRad * RAD2DEG; });
    }
    for (std::size_t k = 0; k < 3; ++k) {
        // Correction of a known point, shift of a free one from its given coordinates.
        add("correction_" + enu[k] + "_m", [&](std::size_t p) {
            const auto i = static_cast<Eigen::Index>(k);
            if (e.known[p]) return e.known[p]->correction(i);
            return free && data.points[p].position ? shiftOf(e, local, p)(i) : NOT_A_NUMBER;
        });
    }
    add("p_value", [&](std::size_t p) { return e.known[p] ? e.known[p]->pValue : NOT_A_NUMBER; });
    t.addText("test", test);
    t.addText("type", {"spatial"});
    const std::array<std::string, 3> names = data.frame.names();
    t.addText("coordinates", {names[0] + ", " + names[1] + ", " + names[2]});
    t.addText("axes", {isLocal ? c.planeAxes : "en"});
    t.addText("origin", {isLocal ? "given" : "middle"});
    t.add("confidence", s.confidenceLevel);
    t.addText("task", {c.task});
    t.addText("datum", {s.datum});
    t.add("sigma0", c.isPlan() ? NOT_A_NUMBER : e.sigma0);
    t.add("redundancy", static_cast<double>(e.dof));
    t.addText("variance", {c.isPlan() ? "a_priori" : c.variance});
    t.add("refraction", e.refraction);
    t.add("sigma_refraction", e.sigmaRefraction);
    t.write(m_cfg.csvDir / (base + "positions.csv"));

    const Measurements m = measurementsOf(data, e);
    writeMeasurementCsv<3>(m_cfg.csvDir / (base + "measurements.csv"), m.texts, m.values, m.sigmas,
                           e.observations, angleUnit(s.angleUnit), c.significance, s.power,
                           c.isPlan());
    writeCovarianceCsv(m_cfg.csvDir / (base + "covariance.csv"), unknownOf(data, local), local.covariance);
}

} // namespace loki::geodesy
