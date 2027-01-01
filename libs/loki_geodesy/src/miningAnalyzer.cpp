#include <loki/geodesy/miningAnalyzer.hpp>

#include "areaTable.hpp"

#include <loki/core/exceptions.hpp>
#include <loki/core/logger.hpp>

#include <algorithm>
#include <cmath>
#include <limits>

using namespace loki;

namespace loki::geodesy {

namespace {

constexpr double FINISHED      = 0.01;      // remaining share at the end of the development
constexpr int    HISTORY_STEPS = 100;

} // namespace

PrincipalValues principalValues(const Eigen::Matrix2d& m)
{
    const double middle = 0.5 * (m(0, 0) + m(1, 1)), half = 0.5 * (m(0, 0) - m(1, 1));
    const double shear  = 0.5 * (m(0, 1) + m(1, 0)), radius = std::hypot(half, shear);
    const double angle  = 0.5 * std::atan2(shear, half);
    return {middle + radius, middle - radius, {std::cos(angle), std::sin(angle)}};
}

MiningAnalyzer::MiningAnalyzer(const DeformationAppConfig& cfg) : m_cfg(cfg) {}

MiningResult MiningAnalyzer::estimate(const MiningData& data) const
{
    if (data.panels.empty()) throw DataException("MiningAnalyzer: no panels.");
    const MiningConfig&     c = m_cfg.deformation.mining;
    const KnotheParameters  rock{c.tanBeta, c.horizontalFactor, c.timeRate};
    MiningResult            r;
    std::vector<MinedStrip> strips;
    double                  start = std::numeric_limits<double>::max(), end = -start;
    std::vector<std::vector<Eigen::Vector2d>> areas;
    Eigen::Vector2d lower = data.panels[0].vertices.at(0), upper = lower;
    for (const MinedPanel& p : data.panels) {
        const std::vector<MinedStrip> own = minedStrips(p, rock);
        strips.insert(strips.end(), own.begin(), own.end());
        r.radii.push_back(own.front().radius);
        areas.push_back(p.vertices);
        for (const Eigen::Vector2d& v : p.vertices) {
            lower = lower.cwiseMin(v);
            upper = upper.cwiseMax(v);
        }
        start = std::min(start, p.start);
        end   = std::max(end, p.end);
    }

    // Shares of the strips: rows of times, the last one is the final state.
    const auto shares = [&](const std::vector<double>& times, bool withFinal) {
        std::vector<std::vector<double>> out;
        for (const double t : times) {
            out.emplace_back();
            for (const MinedStrip& s : strips) out.back().push_back(timeShare(s, t, rock));
        }
        if (withFinal) out.emplace_back(strips.size(), 1.0);
        return out;
    };
    const auto states = [&](const Eigen::Vector2d& point, const std::vector<std::vector<double>>& share) {
        std::vector<GroundState> out(share.size());
        for (std::size_t k = 0; k < strips.size(); ++k) {
            const GroundState whole = finalState(strips[k], point, rock);
            for (std::size_t i = 0; i < share.size(); ++i) {
                if (share[i][k] > 0.0) out[i].add(whole, share[i][k]);
            }
        }
        return out;
    };

    const double extent = 0.5 * (upper - lower).maxCoeff();
    r.map = mapNodes(areas, false, c.mapPoints,
                     c.mapMargin * *std::max_element(r.radii.begin(), r.radii.end()) / extent);
    const std::vector<std::vector<double>> byDate = shares(data.dates, true);
    r.maps.assign(byDate.size(), std::vector<GroundState>(r.map.size()));
    for (std::size_t p = 0; p < r.map.size(); ++p) {
        const std::vector<GroundState> s = states(r.map[p], byDate);
        for (std::size_t i = 0; i < s.size(); ++i) r.maps[i][p] = s[i];
    }

    if (rock.timeRate > 0.0) end -= std::log(FINISHED) / rock.timeRate;
    if (data.timed && end > start) {
        for (int i = 0; i <= HISTORY_STEPS; ++i) {
            r.times.push_back(start + (end - start) * i / HISTORY_STEPS);
        }
    }
    const std::vector<std::vector<double>> byTime = shares(r.times, true);
    for (const Eigen::Vector2d& p : data.points) {
        std::vector<GroundState> s = states(p, byTime);
        r.points.push_back(s.back());
        s.pop_back();
        r.history.push_back(std::move(s));
    }
    return r;
}

MiningResult MiningAnalyzer::run(const MiningData& data) const
{
    MiningResult r = estimate(data);
    LOKI_INFO("MiningAnalyzer: " + std::to_string(r.points.size()) + " points, "
              + std::to_string(r.maps.size()) + " maps with " + std::to_string(r.map.size()) + " nodes");
    _writeProtocol(data, r);
    _writeCsv(data, r);
    return r;
}

} // namespace loki::geodesy
