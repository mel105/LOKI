#include <loki/geodesy/networkAnalyzer.hpp>

#include <loki/core/exceptions.hpp>
#include <loki/core/logger.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <unordered_map>

using namespace loki;

namespace loki::geodesy {

namespace {

constexpr double MM                 = 1.0e-3;
constexpr double MAX_DISAGREEMENT_M = 1.0e-6;   // of the two methods, far below any measurement

} // namespace

NetworkAnalyzer::NetworkAnalyzer(const NetworkAppConfig& cfg) : m_cfg(cfg) {}

NetworkResult NetworkAnalyzer::estimate(const NetworkData& data) const
{
    const NetworkConfig&                         c = m_cfg.network;
    NetworkResult                                result;
    std::unordered_map<std::string, std::size_t> rows;
    for (std::size_t i = 0; i < data.points.size(); ++i) {
        if (!rows.emplace(data.points[i].id, i).second) {
            throw DataException("Point '" + data.points[i].id + "' is twice in the file with the "
                                "points.");
        }
    }

    // Points in the order of their file, then those that only the measurements have.
    std::unordered_map<std::string, bool> measured;
    for (const NetworkObservationRow& o : data.observations) {
        measured[o.from] = true;
        measured[o.to]   = true;
    }
    std::unordered_map<std::string, std::size_t> index;
    for (const NetworkPointRow& p : data.points) {
        if (!measured.contains(p.id)) {
            result.unused.push_back(p.id);
            continue;
        }
        index.emplace(p.id, result.points.size());
        result.points.push_back({p.id, p.height, p.sigmaMm * MM});
        result.plan.push_back(p.plan);
    }
    const auto indexOf = [&](const std::string& id) {
        const auto [it, isNew] = index.emplace(id, result.points.size());
        if (isNew) {
            result.points.push_back({id, std::nullopt, 0.0});
            result.plan.emplace_back();
        }
        return it->second;
    };
    for (const NetworkObservationRow& o : data.observations) {
        const double sigma = c.weights == "sigma" ? o.weight : c.unitSigmaMm * std::sqrt(o.weight);
        const std::size_t from = indexOf(o.from);
        const std::size_t to   = indexOf(o.to);
        result.observations.push_back({from, to, o.difference, sigma * MM});
        result.weightColumn.push_back(o.weight);
    }

    result.closures = levellingClosures(result.points, result.observations);
    LevellingSettings settings;
    settings.scaleBySigma0  = c.variance == "a_posteriori";
    settings.removeOutliers = c.outliers == "remove";
    settings.significance   = c.significance;
    result.estimate = adjustLevelling(result.points, result.observations, settings);

    double sum = 0.0, count = 0.0;
    for (const LevellingClosure& k : result.closures) {
        const bool good = std::all_of(k.steps.begin(), k.steps.end(), [&](const LevellingStep& s) {
            return result.estimate.observations[s.observation].used;
        });
        if (!k.isLoop || !good) continue;
        sum += std::pow(k.closure / k.sigma, 2);
        count += 1.0;
    }
    result.loopSigma = count > 0.0
                           ? std::sqrt(sum / count) * (c.weights == "sigma" ? 1.0 : c.unitSigmaMm)
                           : std::numeric_limits<double>::quiet_NaN();
    return result;
}

NetworkResult NetworkAnalyzer::run(const NetworkData& data) const
{
    NetworkResult            result = estimate(data);
    const LevellingEstimate& e      = result.estimate;
    LOKI_INFO("NetworkAnalyzer: " + std::to_string(e.unknowns) + " unknown heights, redundancy "
              + std::to_string(e.dof));
    for (const std::string& id : result.unused) {
        LOKI_WARNING("NetworkAnalyzer: point '" + id + "' has no measurement and is not used.");
    }
    const auto over = std::count_if(
        result.closures.begin(), result.closures.end(), [this](const LevellingClosure& k) {
            return std::abs(k.closure) > m_cfg.network.closureLimit * k.sigma;
        });
    if (over > 0) {
        LOKI_WARNING("NetworkAnalyzer: " + std::to_string(over) + " closure(s) over the limit.");
    }
    const auto report = [](const LevellingResidual& r, const std::string& name) {
        if (!r.used) LOKI_WARNING("NetworkAnalyzer: " + name + " was left out as an outlier.");
        else if (r.suspicious) LOKI_WARNING("NetworkAnalyzer: " + name + " may have a gross error"
            + (r.group > 0 ? ", or another one of group " + std::to_string(r.group) : "") + ".");
    };
    for (std::size_t i = 0; i < result.observations.size(); ++i) {
        const LevellingObservation& o = result.observations[i];
        report(e.observations[i], "measurement " + std::to_string(i + 1) + " ("
               + result.points[o.from].id + " - " + result.points[o.to].id + ")");
    }
    for (std::size_t p = 0; p < result.points.size(); ++p) {
        if (e.benchmarks[p]) report(*e.benchmarks[p], "height of '" + result.points[p].id + "'");
    }
    const LevellingComparison& k = e.comparison;
    if (!(std::max({k.height, k.correction, k.sigma}) <= MAX_DISAGREEMENT_M)) {
        LOKI_WARNING("NetworkAnalyzer: the two methods of adjustment do not agree. The accuracy of "
                     "the measurements probably differs too much.");
    }
    const std::string dataset = data.observationsPath.stem().string();
    _writeProtocol(result, dataset);
    _writeCsv(result, dataset);
    return result;
}

} // namespace loki::geodesy
