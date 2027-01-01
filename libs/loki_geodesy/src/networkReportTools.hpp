#pragma once

#include "reportFormat.hpp"

#include <loki/core/logger.hpp>
#include <loki/geodesy/networkConfig.hpp>
#include <loki/geodesy/networkEstimate.hpp>
#include <loki/io/csvTable.hpp>

#include <Eigen/Dense>

#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <iomanip>
#include <limits>
#include <numbers>
#include <ostream>
#include <string>
#include <vector>

/**
 * @file networkReportTools.hpp
 * @brief Parts of the protocol and CSV files shared by the networks in a plane and in space (internal).
 */
namespace loki::geodesy::networkreport {

inline constexpr double TO_MM          = 1000.0;
inline constexpr double PPM            = 1.0e6;
inline constexpr int    M_DECIMALS     = 4;
inline constexpr int    MM_DECIMALS    = 2;
inline constexpr int    ANGLE_DECIMALS = 5;
/// Unknown points whose covariance matrix is still printed in the protocol.
inline constexpr std::size_t MAX_MATRIX = 5;

inline std::string mm(double metres) { return geodesyreport::fixed(metres * TO_MM + 0.0, MM_DECIMALS); }

/// Units of the angles in the files and in the output.
struct AngleUnit {
    std::string name;
    std::string smallName;
    double      perRadian;
    double      smallPerRadian;
};

inline AngleUnit angleUnit(const std::string& name)
{
    if (name == "gon") {
        return {"gon", "mgon", 200.0 / std::numbers::pi, 200.0e3 / std::numbers::pi};
    }
    return {"deg", "arcsec", 180.0 / std::numbers::pi, 180.0 * 3600.0 / std::numbers::pi};
}

/// Measurement as it is shown to the user.
struct MeasurementText {
    std::string type;
    std::string station;
    std::string target;
    std::string second;                     ///< Second target of an angle, otherwise empty.
    bool        isLength{true};             ///< Values in metres, not angles.
    std::vector<std::string> components;    ///< Names of the components of a vector.
    std::string influencePoint{};           ///< The point that its error moves most.
};

template <int D>
const char* verdict(const NetworkResidual<D>& r)
{
    if (!r.used) return "left out";
    if (std::isnan(r.pValue) && !r.suspicious) return "cannot be tested";
    return r.suspicious ? "SUSPICIOUS" : "ok";
}

template <int D>
std::string verdictWithGroup(const NetworkResidual<D>& r)
{
    return verdict(r) + (r.group > 0 ? ", group " + std::to_string(r.group) : std::string());
}

/// Warnings in the log for unused points, suspicious measurements and known points.
template <typename Data, typename Estimate>
void logVerdicts(const std::string& program, const Data& data, const Estimate& e)
{
    for (const std::string& id : data.unused) {
        LOKI_WARNING(program + ": point '" + id + "' has no measurement and is not used.");
    }
    const auto report = [&](const auto& r, const std::string& name) {
        if (!r.used) LOKI_WARNING(program + ": " + name + " was left out as an outlier.");
        else if (r.suspicious) LOKI_WARNING(program + ": " + name + " may have a gross error"
            + (r.group > 0 ? ", or another one of group " + std::to_string(r.group) : "") + ".");
    };
    for (std::size_t i = 0; i < data.observations.size(); ++i) {
        const auto& o = data.observations[i];
        report(e.observations[i], "measurement " + std::to_string(i + 1) + " ("
               + data.points[o.station].id + " - " + data.points[o.target].id + ")");
    }
    for (std::size_t p = 0; p < data.points.size(); ++p) {
        if (e.known[p]) report(*e.known[p], "position of '" + data.points[p].id + "'");
    }
}

/// Settings of both adjustments from the configuration.
inline void fillSettings(NetworkSettings& s, const NetworkConfig& c, const HorizontalNetworkConfig& h)
{
    s.free           = h.datum == "free";
    s.estimateScale  = h.estimateScale;
    // The values of a plan fit exactly, there is no sigma0 and no outlier.
    s.scaleBySigma0  = c.variance == "a_posteriori" && !c.isPlan();
    s.removeOutliers = c.outliers == "remove" && !c.isPlan();
    s.significance   = c.significance;
    s.power          = h.power;
}

inline const char* roleName(NetworkPointRole role, bool free)
{
    if (free || role == NetworkPointRole::NEW) return "new";
    return role == NetworkPointRole::FIXED ? "fixed" : "weighted";
}

/// Lines with the unknowns, redundancy, sigma0 and its test.
template <int D>
void writeSummary(std::ostream& f, const NetworkEstimate<D>& e, const NetworkConfig& c,
                  bool estimateScale, const std::string& scaleNote)
{
    using geodesyreport::fixed;
    if (c.isPlan()) {
        f << "  Unknowns         : " << e.unknowns << "\n"
          << "  Redundancy       : " << e.dof << "\n"
          << "  Accuracy below   : expected, from the coordinates and the accuracy of the instruments\n";
        if (estimateScale) {
            f << "  Scale of distances: unknown, sigma " << fixed(e.sigmaScale * PPM, 3) << " ppm\n";
        }
        return;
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
    if (estimateScale) {
        f << "  Scale of distances: " << fixed(e.scale * PPM, 3) << " ppm, sigma "
          << fixed(e.sigmaScale * PPM, 3) << " ppm (measured = (1 + scale) * " << scaleNote << ")\n";
    }
}

/// Table of the measurements with their corrections and tests.
template <int D>
void writeMeasurementTable(std::ostream& f, const std::vector<MeasurementText>& texts,
                           const std::vector<Eigen::Matrix<double, D, 1>>& values,
                           const std::vector<NetworkResidual<D>>& residuals, const AngleUnit& unit,
                           double significance, double power)
{
    using geodesyreport::fixed;
    const auto cell = [&f](int width, const std::string& text) { f << std::setw(width) << text; };
    f << "\nMEASUREMENTS\n"
      << "  Values in m and " << unit.name << ", corrections (adjusted minus measured) and errors in mm and "
      << unit.smallName << ".\n"
      << "  Redund.: share of an error of the measurement that its correction shows, 0 - 1.\n"
      << "  p-value: chance of such a correction without a gross error, test level " << significance
      << ".\n"
      << "  Detect.: smallest error that the test finds with a probability of "
      << fixed(100.0 * power, 0) << " %. Influence: how far such an error\n"
      << "  moves the most sensitive point [mm]. Error: estimate if only this measurement is wrong.\n\n  ";
    cell(5, "no."); cell(11, "type"); cell(24, "points"); cell(16, "measured"); cell(10, "corr.");
    cell(10, "sigma"); cell(8, "redund."); cell(9, "p-value"); cell(9, "detect."); cell(10, "influence");
    f << "test\n  " << std::string(118, '-') << "\n";
    for (std::size_t i = 0; i < texts.size(); ++i) {
        const MeasurementText&    o     = texts[i];
        const NetworkResidual<D>& r     = residuals[i];
        const double              big   = o.isLength ? 1.0 : unit.perRadian;
        const double              small = o.isLength ? TO_MM : unit.smallPerRadian;
        for (int k = 0; k < r.dimension; ++k) {
            f << "  ";
            cell(5, k == 0 ? std::to_string(i + 1) : "");
            cell(11, o.type + (r.dimension > 1 ? " " + o.components[static_cast<std::size_t>(k)] : ""));
            cell(24, k == 0 ? o.station + " - " + o.target
                                  + (o.second.empty() ? "" : " - " + o.second) + " " : "");
            cell(16, fixed(values[i](k) * big, o.isLength ? M_DECIMALS : ANGLE_DECIMALS));
            cell(10, fixed(r.correction(k) * small + 0.0, MM_DECIMALS));
            cell(10, fixed(r.sigmaAdjusted(k) * small, MM_DECIMALS));
            if (k == 0) {
                cell(8, r.used ? fixed(r.redundancy, 2) : "-");
                cell(9, r.used ? fixed(r.pValue, 5) : "-");
                cell(9, fixed(r.detectable * small, 1));
                cell(10, fixed(r.influence * TO_MM, 1));
                f << verdictWithGroup(r);
                if (r.suspicious || !r.used) {
                    f << ", error ";
                    for (int j = 0; j < r.dimension; ++j) {
                        f << (j > 0 ? ", " : "") << fixed(r.grossError(j) * small, MM_DECIMALS);
                    }
                }
            }
            f << "\n";
        }
    }
    if (std::any_of(residuals.begin(), residuals.end(), [](const auto& r) { return r.group > 0; })) {
        f << "\n  Group: one of its measurements is wrong, but the network cannot tell which one, because\n"
          << "  they are checked only together. They are never left out. Measure them again.\n";
    }
}

/// Table of planned measurements: how accurate they will be and which errors will be found.
template <int D>
void writePlanTable(std::ostream& f, const std::vector<MeasurementText>& texts,
                    const std::vector<Eigen::Matrix<double, D, 1>>& values,
                    const std::vector<Eigen::Matrix<double, D, 1>>& sigmas,
                    const std::vector<NetworkResidual<D>>& residuals, const AngleUnit& unit,
                    double significance, double power)
{
    using geodesyreport::fixed;
    const auto cell = [&f](int width, const std::string& text) { f << std::setw(width) << text; };
    f << "\nPLANNED MEASUREMENTS\n"
      << "  Expected values in m and " << unit.name << ", accuracy and errors in mm and " << unit.smallName
      << ". Sigma: of the instrument, adj.: after the adjustment.\n"
      << "  Redund.: share of an error of the measurement that its correction shows, 0 - 1.\n"
      << "  Detect.: smallest error that the test (level " << significance << ") finds with a probability of "
      << fixed(100.0 * power, 0) << " %.\n"
      << "  Influence: how far such an error moves the point in the last column [mm].\n\n  ";
    cell(5, "no."); cell(11, "type"); cell(24, "points"); cell(16, "expected"); cell(9, "sigma");
    cell(9, "adj."); cell(9, "redund."); cell(10, "detect."); cell(11, "influence");
    f << "point\n  " << std::string(118, '-') << "\n";
    for (std::size_t i = 0; i < texts.size(); ++i) {
        const MeasurementText&    o     = texts[i];
        const NetworkResidual<D>& r     = residuals[i];
        const double              big   = o.isLength ? 1.0 : unit.perRadian;
        const double              small = o.isLength ? TO_MM : unit.smallPerRadian;
        for (int k = 0; k < r.dimension; ++k) {
            f << "  ";
            cell(5, k == 0 ? std::to_string(i + 1) : "");
            cell(11, o.type + (r.dimension > 1 ? " " + o.components[static_cast<std::size_t>(k)] : ""));
            cell(24, k == 0 ? o.station + " - " + o.target
                                  + (o.second.empty() ? "" : " - " + o.second) + " " : "");
            cell(16, fixed(values[i](k) * big + 0.0, o.isLength ? M_DECIMALS : ANGLE_DECIMALS));
            cell(9, fixed(sigmas[i](k) * small, MM_DECIMALS));
            cell(9, fixed(r.sigmaAdjusted(k) * small, MM_DECIMALS));
            if (k == 0) {
                cell(9, fixed(r.redundancy, 2));
                if (std::isnan(r.detectable)) {
                    f << "no error can be found";
                } else {
                    cell(10, fixed(r.detectable * small, 1));
                    cell(11, fixed(r.influence * TO_MM, 1));
                    f << o.influencePoint;
                }
            }
            f << "\n";
        }
    }
    const auto unchecked = std::count_if(residuals.begin(), residuals.end(),
                                         [](const auto& r) { return std::isnan(r.detectable); });
    if (unchecked > 0) {
        f << "\n  Nothing checks " << unchecked << " measurement(s). Their errors would go to the coordinates "
          << "unseen, add other ones.\n";
    }
}

/// Orientations of the sets of directions, nothing without sets.
template <int D>
void writeOrientations(std::ostream& f, const std::vector<std::string>& sets,
                       const NetworkEstimate<D>& e, const AngleUnit& unit)
{
    using geodesyreport::fixed;
    if (sets.empty()) return;
    const auto cell = [&f](int width, const std::string& text) { f << std::setw(width) << text; };
    f << "\nORIENTATIONS OF THE SETS OF DIRECTIONS\n  Bearing of the zero of the circle.\n\n  ";
    cell(24, "station, set"); cell(16, "[" + unit.name + "]");
    f << "sigma [" << unit.smallName << "]\n  " << std::string(56, '-') << "\n";
    for (std::size_t s = 0; s < sets.size(); ++s) {
        const bool used = s < e.orientations.size();
        f << "  ";
        cell(24, sets[s] + " ");
        cell(16, used ? fixed(e.orientations[s] * unit.perRadian, ANGLE_DECIMALS) : "-");
        f << (used ? fixed(e.sigmaOrientations[s] * unit.smallPerRadian, MM_DECIMALS) : "-") << "\n";
    }
}

/// Coordinates that are not fixed, with the rows of the covariance matrix.
struct UnknownCoordinates {
    std::size_t               points{0};
    std::vector<std::string>  names;        ///< Point and axis.
    std::vector<Eigen::Index> rows;
};

template <int D>
UnknownCoordinates unknownCoordinates(const std::vector<std::string>& ids, const Eigen::MatrixXd& covariance,
                                      const std::array<std::string, static_cast<std::size_t>(D)>& axis)
{
    UnknownCoordinates out;
    for (std::size_t p = 0; p < ids.size(); ++p) {
        const auto first = static_cast<Eigen::Index>(p) * D;
        if (!(covariance.template block<D, D>(first, first).trace() > 0.0)) continue;
        ++out.points;
        for (std::size_t k = 0; k < axis.size(); ++k) {
            out.names.push_back(ids[p] + " " + axis[k]);
            out.rows.push_back(first + static_cast<Eigen::Index>(k));
        }
    }
    return out;
}

/// Covariance matrix in the protocol, or the name of its file when it is large.
inline void writeCovariance(std::ostream& f, const UnknownCoordinates& u, const Eigen::MatrixXd& covariance,
                            const std::string& csvName)
{
    const auto cell = [&f](int width, const std::string& text) { f << std::setw(width) << text; };
    f << "\nCOVARIANCE MATRIX OF THE COORDINATES [mm^2]\n";
    if (u.points > MAX_MATRIX) {
        f << "  " << u.points << " points, see " << csvName << ".\n";
        return;
    }
    f << "  " << std::setw(12) << "";
    for (const std::string& name : u.names) cell(11, name + " ");
    f << "\n";
    for (std::size_t i = 0; i < u.rows.size(); ++i) {
        f << "  ";
        cell(12, u.names[i] + " ");
        for (const Eigen::Index k : u.rows) {
            cell(11, geodesyreport::fixed(covariance(u.rows[i], k) * TO_MM * TO_MM + 0.0, 3));
        }
        f << "\n";
    }
}

/// CSV with the upper triangle: a line for each pair of coordinates. Nothing for an exact fit.
inline void writeCovarianceCsv(const std::filesystem::path& path, const UnknownCoordinates& u,
                               const Eigen::MatrixXd& c)
{
    if (u.names.empty()) return;
    std::vector<std::string> a, b;
    std::vector<double>      covariance, correlation;
    for (std::size_t i = 0; i < u.rows.size(); ++i) {
        for (std::size_t k = i; k < u.rows.size(); ++k) {
            const double v = c(u.rows[i], u.rows[k]);
            const double s = std::sqrt(c(u.rows[i], u.rows[i]) * c(u.rows[k], u.rows[k]));
            a.push_back(u.names[i]);
            b.push_back(u.names[k]);
            covariance.push_back(v);
            correlation.push_back(s > 0.0 ? std::clamp(v / s, -1.0, 1.0)
                                          : std::numeric_limits<double>::quiet_NaN());
        }
    }
    loki::io::CsvTable t;
    t.addText("point_1", a);
    t.addText("point_2", b);
    t.add("covariance_m2", covariance);
    t.add("correlation", correlation);
    t.write(path);
}

/// CSV with the measurements; the other components of a vector have their own columns.
template <int D>
void writeMeasurementCsv(const std::filesystem::path& path, const std::vector<MeasurementText>& texts,
                         const std::vector<Eigen::Matrix<double, D, 1>>& values,
                         const std::vector<Eigen::Matrix<double, D, 1>>& sigmas,
                         const std::vector<NetworkResidual<D>>& residuals, const AngleUnit& unit,
                         double significance, double power, bool isPlan)
{
    constexpr double NONE = std::numeric_limits<double>::quiet_NaN();
    std::vector<std::string> type, station, target, second, units, test;
    for (std::size_t i = 0; i < texts.size(); ++i) {
        type.push_back(texts[i].type);
        station.push_back(texts[i].station);
        target.push_back(texts[i].target);
        second.push_back(texts[i].second.empty() ? "-" : texts[i].second);
        units.push_back(texts[i].isLength ? "mm" : unit.smallName);
        // Values that fit exactly would pass every test.
        const bool untested = std::isnan(residuals[i].detectable);
        test.emplace_back(!isPlan ? verdict(residuals[i]) : untested ? "cannot be tested" : "planned");
    }
    loki::io::CsvTable t;
    t.addText("type", type);
    t.addText("station", station);
    t.addText("target", target);
    t.addText("second_target", second);
    const auto add = [&](const std::string& name, auto value) {
        std::vector<double> column;
        for (std::size_t i = 0; i < texts.size(); ++i) column.push_back(value(i));
        t.add(name, column);
    };
    const auto big   = [&](std::size_t i) { return texts[i].isLength ? 1.0 : unit.perRadian; };
    const auto small = [&](std::size_t i) { return texts[i].isLength ? TO_MM : unit.smallPerRadian; };
    for (Eigen::Index k = 0; k < D; ++k) {
        const std::string end = k == 0 ? "" : "_" + std::to_string(k + 1);
        const auto component = [&, k](const std::string& name, auto vector, auto factor) {
            add(name + end, [&, k](std::size_t i) {
                return k < residuals[i].dimension ? vector(i)(k) * factor(i) : NONE;
            });
        };
        component(isPlan ? "expected" : "measured", [&](std::size_t i) { return values[i]; }, big);
        component("sigma", [&](std::size_t i) { return sigmas[i]; }, small);
        if (!isPlan) {
            component("correction", [&](std::size_t i) { return residuals[i].correction; }, small);
        }
        component("sigma_correction", [&](std::size_t i) { return residuals[i].sigmaCorrection; }, small);
        component("sigma_adjusted", [&](std::size_t i) { return residuals[i].sigmaAdjusted; }, small);
        if (!isPlan) {
            component("gross_error", [&](std::size_t i) { return residuals[i].grossError; }, small);
        }
    }
    t.addText("unit", units);
    add("redundancy", [&](std::size_t i) { return residuals[i].redundancy; });
    if (!isPlan) add("p_value", [&](std::size_t i) { return residuals[i].pValue; });
    add("detectable", [&](std::size_t i) { return residuals[i].detectable * small(i); });
    add("influence_m", [&](std::size_t i) { return residuals[i].influence; });
    if (isPlan) {
        std::vector<std::string> moved;
        for (const MeasurementText& o : texts) moved.push_back(o.influencePoint);
        t.addText("influence_point", moved);
    }
    t.addText("test", test);
    add("group", [&](std::size_t i) { return static_cast<double>(residuals[i].group); });
    t.add("significance", significance);
    t.add("power", power);
    t.write(path);
}

} // namespace loki::geodesy::networkreport
