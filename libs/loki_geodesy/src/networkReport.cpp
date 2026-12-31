/**
 * @file networkReport.cpp
 * @brief Protocol and CSV files of NetworkAnalyzer.
 */
#include <loki/geodesy/networkAnalyzer.hpp>

#include "reportFormat.hpp"

#include <loki/core/exceptions.hpp>
#include <loki/core/logger.hpp>
#include <loki/io/csvTable.hpp>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <limits>
#include <system_error>

using namespace loki;
using namespace loki::geodesyreport;

namespace loki::geodesy {

namespace {

constexpr double      TO_MM           = 1000.0;
constexpr double      NOT_A_NUMBER    = std::numeric_limits<double>::quiet_NaN();
constexpr int         M_DECIMALS      = 5;
constexpr int         MM_DECIMALS     = 2;
constexpr std::size_t MAX_MATRIX      = 12;       // unknown heights with the matrix in the protocol
constexpr std::size_t MAX_ROUTE_NAMES = 12;

std::string mm(double metres) { return fixed(metres * TO_MM + 0.0, MM_DECIMALS); }

double sigmaOf(const LevellingEstimate& e, std::size_t p)
{
    const auto i = static_cast<Eigen::Index>(p);
    return std::sqrt(std::max(0.0, e.covariance(i, i)));
}

bool isFixed(const LevellingPoint& p) { return p.height && !(p.sigma > 0.0); }

const char* verdict(const LevellingResidual& r)
{
    if (!r.used) return "left out";
    if (std::isnan(r.pValue) && !r.suspicious) return "cannot be tested";
    return r.suspicious ? "SUSPICIOUS" : "ok";
}

std::string verdictWithGroup(const LevellingResidual& r)
{
    return verdict(r) + (r.group > 0 ? ", group " + std::to_string(r.group) : std::string());
}

/// Name of the fourth column of the measurements.
std::string weightTitle(const std::string& weights)
{
    if (weights == "length") return "length[km]";
    return weights == "setups" ? "setups" : "sigma [mm]";
}

/// Sum of the fourth column along a closure; accuracies add up as squares.
double totalWeight(const NetworkResult& r, const LevellingClosure& k, bool isSigma)
{
    double sum = 0.0;
    for (const LevellingStep& s : k.steps) {
        const double w = r.weightColumn[s.observation];
        sum += isSigma ? w * w : w;
    }
    return isSigma ? std::sqrt(sum) : sum;
}

/// Names of the points along a closure.
std::string routeOf(const NetworkResult& r, const LevellingClosure& k, std::size_t maxNames)
{
    std::string out = r.points[k.start].id;
    std::size_t names = 1;
    for (const LevellingStep& s : k.steps) {
        const LevellingObservation& o = r.observations[s.observation];
        if (++names > maxNames) return out + " - ...";
        out += " - " + r.points[s.forward ? o.to : o.from].id;
    }
    return out;
}

} // namespace

// -----------------------------------------------------------------------------
//  Protocol
// -----------------------------------------------------------------------------

void NetworkAnalyzer::_writeProtocol(const NetworkResult& result, const std::string& dataset) const
{
    std::filesystem::create_directories(m_cfg.protocolsDir);
    const std::filesystem::path path = m_cfg.protocolsDir / ("network_" + dataset + "_protocol.txt");
    std::ofstream f(path);
    if (!f.is_open()) throw IoException("NetworkAnalyzer: cannot write " + path.string());

    const NetworkConfig&     c = m_cfg.network;
    const LevellingEstimate& e = result.estimate;
    const std::string        rule(110, '=');
    const std::string        line(108, '-');
    const auto cell  = [&f](int width, const std::string& text) { f << std::setw(width) << text; };
    const auto count = [&](auto condition) {
        return std::count_if(result.points.begin(), result.points.end(), condition);
    };
    const auto left = std::count_if(e.observations.begin(), e.observations.end(),
                                    [](const LevellingResidual& r) { return !r.used; });
    const std::string unit  = c.weights == "length" ? "1 km" : "one setup";
    const std::string sigma = fixed(c.unitSigmaMm, 3) + " mm";

    f << std::left << rule << "\n  LOKI NETWORK PROTOCOL: LEVELLING\n" << rule << "\n"
      << "  Points           : " << c.points.file << "\n"
      << "  Measurements     : " << c.observations.file << ", " << result.observations.size()
      << " height differences, left out " << left << "\n"
      << "  Known heights    : " << count(isFixed) << " fixed, "
      << count([](const LevellingPoint& p) { return p.height && p.sigma > 0.0; })
      << " with an accuracy\n"
      << "  Unknown heights  : "
      << count([](const LevellingPoint& p) { return !p.height; }) << "\n"
      << "  Given accuracy   : "
      << (c.weights == "sigma" ? std::string("own for every measurement")
          : sigma + " for " + unit + ", grows with the square root of the "
                + (c.weights == "length" ? "length" : "number of setups")) << "\n"
      << "  Redundancy       : " << e.dof << "\n"
      << "  Sigma0           : " << fixed(e.sigma0, 4)
      << " (1 = the measurements fit as well as their accuracy says)\n";
    if (e.dof > 0) {
        f << "  Test of sigma0   : p-value " << fixed(e.globalPValue, 4)
          << (e.globalPValue < c.significance ? ", the given accuracy does not agree with the fit\n"
                                              : ", the given accuracy agrees with the fit\n");
        if (c.weights != "sigma") {
            f << "  Accuracy found   : " << fixed(e.sigma0 * c.unitSigmaMm, 3) << " mm for " << unit
              << " from the adjustment";
            if (!std::isnan(result.loopSigma)) {
                f << ", " << fixed(result.loopSigma, 3) << " mm from the closures of the loops";
            }
            f << "\n";
        }
    }
    f << "  Accuracy below   : " << (c.variance == "a_posteriori" && e.dof > 0
                                         ? "multiplied by sigma0 (a posteriori)"
                                         : "from the given accuracy (a priori)") << "\n";
    if (!result.unused.empty()) {
        f << "  Not used         : " << result.unused.size() << " point(s) without measurements\n";
    }

    f << "\nCLOSURES BEFORE THE ADJUSTMENT\n"
      << "  Loop: sum of the height differences. Line: sum minus the difference of the known heights.\n"
      << "  Limit: " << fixed(c.closureLimit, 2) << " x standard deviation of the closure.\n\n  ";
    if (result.closures.empty()) {
        f << "The network has no loop and no line between two known heights: nothing checks it.\n";
    } else {
        cell(5, "no."); cell(6, "type"); cell(13, weightTitle(c.weights)); cell(14, "closure[mm]");
        cell(12, "limit[mm]"); cell(8, "test"); f << "route\n  " << line << "\n";
        for (std::size_t i = 0; i < result.closures.size(); ++i) {
            const LevellingClosure& k     = result.closures[i];
            const double            limit = c.closureLimit * k.sigma;
            f << "  ";
            cell(5, std::to_string(i + 1)); cell(6, k.isLoop ? "loop" : "line");
            cell(13, fixed(totalWeight(result, k, c.weights == "sigma"), 3));
            cell(14, mm(k.closure)); cell(12, mm(limit));
            cell(8, std::abs(k.closure) > limit ? "OVER" : "ok");
            f << routeOf(result, k, MAX_ROUTE_NAMES) << "\n";
        }
    }

    f << "\nADJUSTED HEIGHTS\n\n  ";
    cell(16, "point"); cell(18, "height [m]"); cell(14, "sigma [mm]"); cell(18, "known [m]");
    cell(16, "correction[mm]"); f << "note\n  " << line << "\n";
    for (std::size_t p = 0; p < result.points.size(); ++p) {
        const LevellingPoint& point = result.points[p];
        f << "  ";
        cell(16, point.id + " ");
        cell(18, fixed(e.heights(static_cast<Eigen::Index>(p)), M_DECIMALS));
        cell(14, isFixed(point) ? "-" : mm(sigmaOf(e, p)));
        cell(18, point.height ? fixed(*point.height, M_DECIMALS) : "");
        cell(16, e.benchmarks[p] ? mm(e.benchmarks[p]->correction) : "");
        f << (isFixed(point) ? "fixed"
              : e.benchmarks[p] ? "sigma " + mm(point.sigma) + " mm, test: "
                                      + verdictWithGroup(*e.benchmarks[p])
                                : "") << "\n";
    }

    f << "\nMEASUREMENTS\n"
      << "  Correction: adjusted minus measured. Redundancy: share of an error of the measurement that\n"
      << "  its correction shows, 0 - 1. p-value: chance of such a correction without a gross error,\n"
      << "  test level " << c.significance << ". Error: estimate if only this measurement is wrong.\n\n  ";
    cell(5, "no."); cell(22, "from - to"); cell(14, "measured[m]"); cell(12, "corr.[mm]");
    cell(14, "adjusted[m]"); cell(11, "sigma[mm]"); cell(8, "redund."); cell(9, "p-value");
    f << "test\n  " << line << "\n";
    for (std::size_t i = 0; i < result.observations.size(); ++i) {
        const LevellingObservation& o = result.observations[i];
        const LevellingResidual&    r = e.observations[i];
        f << "  ";
        cell(5, std::to_string(i + 1));
        cell(22, result.points[o.from].id + " - " + result.points[o.to].id + " ");
        cell(14, fixed(o.difference, M_DECIMALS)); cell(12, mm(r.correction));
        cell(14, fixed(o.difference + r.correction, M_DECIMALS)); cell(11, mm(r.sigmaAdjusted));
        cell(8, r.used ? fixed(r.redundancy, 2) : "-"); cell(9, r.used ? fixed(r.pValue, 5) : "-");
        f << verdictWithGroup(r);
        if (r.suspicious || !r.used) f << ", error " << mm(r.grossError) << " mm";
        f << "\n";
    }
    const bool groups = std::any_of(e.observations.begin(), e.observations.end(),
                                    [](const LevellingResidual& r) { return r.group > 0; });
    if (groups) {
        f << "\n  Group: one of its measurements is wrong, but the network cannot tell which one, because\n"
          << "  they are checked only together. They are never left out. Measure them again.\n";
    }

    std::vector<std::size_t> free;
    for (std::size_t p = 0; p < result.points.size(); ++p) {
        if (!isFixed(result.points[p])) free.push_back(p);
    }
    f << "\nCOVARIANCE MATRIX OF THE HEIGHTS [mm^2]\n";
    if (free.size() > MAX_MATRIX) {
        f << "  " << free.size() << " points, see network_" << dataset << "_covariance.csv.\n";
    } else {
        f << "  " << std::setw(12) << "";
        for (const std::size_t p : free) cell(12, result.points[p].id + " ");
        f << "\n";
        for (const std::size_t p : free) {
            f << "  ";
            cell(12, result.points[p].id + " ");
            for (const std::size_t q : free) {
                cell(12, fixed(e.covariance(static_cast<Eigen::Index>(p),
                                            static_cast<Eigen::Index>(q)) * TO_MM * TO_MM + 0.0, 4));
            }
            f << "\n";
        }
    }

    const LevellingComparison& k = e.comparison;
    f << "\nCHECK BY THE SECOND METHOD\n"
      << "  The network was adjusted twice: by unknown heights (" << e.unknowns
      << " unknowns) and by conditions\n  (" << k.conditions
      << " loops and lines). Largest difference of the two results:\n"
      << "    heights " << scientific(k.height * TO_MM, 1) << " mm, corrections "
      << scientific(k.correction * TO_MM, 1) << " mm, standard deviations "
      << scientific(k.sigma * TO_MM, 1) << " mm\n";
    f << "\n" << rule << "\n";
    LOKI_INFO("NetworkAnalyzer: protocol written to " + path.string());
}

// -----------------------------------------------------------------------------
//  CSV
// -----------------------------------------------------------------------------

void NetworkAnalyzer::_writeCsv(const NetworkResult& result, const std::string& dataset) const
{
    const NetworkConfig&     c    = m_cfg.network;
    const LevellingEstimate& e    = result.estimate;
    const std::string        base = "network_" + dataset + "_";
    {
        std::vector<std::string> id, role, test;
        std::vector<double>      x, y, height, sigma, known, knownSigma, correction, pValue;
        for (std::size_t p = 0; p < result.points.size(); ++p) {
            const LevellingPoint& point = result.points[p];
            const auto&           b     = e.benchmarks[p];
            id.push_back(point.id);
            role.emplace_back(isFixed(point) ? "fixed" : b ? "weighted" : "new");
            x.push_back(result.plan[p] ? result.plan[p]->x() : NOT_A_NUMBER);
            y.push_back(result.plan[p] ? result.plan[p]->y() : NOT_A_NUMBER);
            height.push_back(e.heights(static_cast<Eigen::Index>(p)));
            sigma.push_back(sigmaOf(e, p));
            known.push_back(point.height.value_or(NOT_A_NUMBER));
            knownSigma.push_back(point.height ? point.sigma : NOT_A_NUMBER);
            correction.push_back(b ? b->correction : NOT_A_NUMBER);
            pValue.push_back(b ? b->pValue : NOT_A_NUMBER);
            test.emplace_back(b ? verdict(*b) : "-");
        }
        loki::io::CsvTable t;
        t.addText("point", id);
        t.addText("role", role);
        t.add("x_m", x);
        t.add("y_m", y);
        t.add("height_m", height);
        t.add("sigma_m", sigma);
        t.add("known_height_m", known);
        t.add("sigma_known_m", knownSigma);
        t.add("correction_m", correction);
        t.add("p_value", pValue);
        t.addText("test", test);
        t.addText("axes", {c.planeAxes});
        t.add("sigma0", e.sigma0);
        t.add("redundancy", static_cast<double>(e.dof));
        t.write(m_cfg.csvDir / (base + "points.csv"));
    }
    {
        std::vector<std::string> from, to, test;
        for (std::size_t i = 0; i < result.observations.size(); ++i) {
            from.push_back(result.points[result.observations[i].from].id);
            to.push_back(result.points[result.observations[i].to].id);
            test.emplace_back(verdict(e.observations[i]));
        }
        loki::io::CsvTable t;
        t.addText("from", from);
        t.addText("to", to);
        const auto add = [&](const std::string& name, auto value) {
            std::vector<double> column;
            for (std::size_t i = 0; i < result.observations.size(); ++i) column.push_back(value(i));
            t.add(name, column);
        };
        add("measured_m", [&](std::size_t i) { return result.observations[i].difference; });
        add(c.weights == "length" ? "length_km" : c.weights == "setups" ? "setups" : "given_sigma_mm",
            [&](std::size_t i) { return result.weightColumn[i]; });
        add("sigma_m", [&](std::size_t i) { return result.observations[i].sigma; });
        add("correction_m", [&](std::size_t i) { return e.observations[i].correction; });
        add("sigma_correction_m", [&](std::size_t i) { return e.observations[i].sigmaCorrection; });
        add("adjusted_m", [&](std::size_t i) {
            return result.observations[i].difference + e.observations[i].correction;
        });
        add("sigma_adjusted_m", [&](std::size_t i) { return e.observations[i].sigmaAdjusted; });
        add("redundancy", [&](std::size_t i) { return e.observations[i].redundancy; });
        add("p_value", [&](std::size_t i) { return e.observations[i].pValue; });
        add("gross_error_m", [&](std::size_t i) { return e.observations[i].grossError; });
        t.addText("test", test);
        add("group", [&](std::size_t i) { return static_cast<double>(e.observations[i].group); });
        t.add("significance", c.significance);
        t.write(m_cfg.csvDir / (base + "observations.csv"));
    }
    if (result.closures.empty()) {
        // A table of an older run would belong to another network.
        std::error_code ignored;
        std::filesystem::remove(m_cfg.csvDir / (base + "closures.csv"), ignored);
    } else {
        std::vector<std::string> kind, route;
        std::vector<double>      weight, closure, sigma, limit;
        for (const LevellingClosure& k : result.closures) {
            kind.emplace_back(k.isLoop ? "loop" : "line");
            route.push_back(routeOf(result, k, k.steps.size() + 1));
            weight.push_back(totalWeight(result, k, c.weights == "sigma"));
            closure.push_back(k.closure);
            sigma.push_back(k.sigma);
            limit.push_back(c.closureLimit * k.sigma);
        }
        loki::io::CsvTable t;
        t.addText("type", kind);
        t.addText("route", route);
        t.add(c.weights == "length" ? "length_km" : c.weights == "setups" ? "setups" : "given_sigma_mm",
              weight);
        t.add("closure_m", closure);
        t.add("sigma_m", sigma);
        t.add("limit_m", limit);
        t.write(m_cfg.csvDir / (base + "closures.csv"));
    }
    {
        // Upper triangle: a line for each pair of points that are not fixed.
        std::vector<std::string> a, b;
        std::vector<double>      covariance, correlation;
        for (std::size_t p = 0; p < result.points.size(); ++p) {
            if (isFixed(result.points[p])) continue;
            for (std::size_t q = p; q < result.points.size(); ++q) {
                if (isFixed(result.points[q])) continue;
                const double v = e.covariance(static_cast<Eigen::Index>(p),
                                              static_cast<Eigen::Index>(q));
                const double s = sigmaOf(e, p) * sigmaOf(e, q);
                a.push_back(result.points[p].id);
                b.push_back(result.points[q].id);
                covariance.push_back(v);
                correlation.push_back(s > 0.0 ? std::clamp(v / s, -1.0, 1.0) : NOT_A_NUMBER);
            }
        }
        loki::io::CsvTable t;
        t.addText("point_1", a);
        t.addText("point_2", b);
        t.add("covariance_m2", covariance);
        t.add("correlation", correlation);
        t.write(m_cfg.csvDir / (base + "covariance.csv"));
    }
}

} // namespace loki::geodesy
