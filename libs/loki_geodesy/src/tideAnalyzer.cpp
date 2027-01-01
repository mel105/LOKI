#include <loki/geodesy/tideAnalyzer.hpp>

#include <loki/core/exceptions.hpp>
#include <loki/core/logger.hpp>
#include <loki/geodesy/earthOrientation.hpp>
#include <loki/geodesy/skyLoader.hpp>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <optional>
#include <string>

using namespace loki;

namespace loki::geodesy {

namespace {

constexpr double DAY = 86400.0, MINUTE = 60.0;

Eigen::Vector2d placeUnder(const Eigen::Vector3d& body)
{
    constexpr double TO_DEG = 180.0 / std::numbers::pi;
    return {std::atan2(body.z(), body.head<2>().norm()) * TO_DEG, std::atan2(body.y(), body.x()) * TO_DEG};
}

TideGlobe globeAt(const SkyTime& time, const TideRaisers& raisers, bool removePermanent)
{
    constexpr int STEP = 3;     // deg
    TideGlobe     g;
    g.time = time;
    g.moon = placeUnder(raisers.moon);
    g.sun  = placeUnder(raisers.sun);
    for (int lat = -90; lat <= 90; lat += STEP) {
        for (int lon = -180; lon <= 180; lon += STEP) {
            const SolidTide tide({static_cast<double>(lat), static_cast<double>(lon), 0.0});
            g.places.emplace_back(lat, lon);
            g.up.push_back(tide.movement(raisers).total().z() - (removePermanent ? tide.permanent().z() : 0.0));
        }
    }
    return g;
}

} // namespace

TideAnalyzer::TideAnalyzer(const DeformationAppConfig& cfg) : m_cfg(cfg), m_zone(cfg.deformation.tide.timeZone) {}

TideResult TideAnalyzer::estimate(const TideData& data) const
{
    constexpr double  MAX_VALUES = 1.0e6;
    const TideConfig& c          = m_cfg.deformation.tide;
    const double      step       = c.stepMinutes * MINUTE;
    const double      count      = std::floor(c.days * DAY / step * (1.0 + 1.0e-12)) + 1.0;
    if (count * static_cast<double>(data.points.size()) > MAX_VALUES) {
        throw DataException("More than a million values, use a longer step_minutes or fewer points.");
    }
    const SkyTime          first  = m_zone.toTime(parseCalendar(c.start, "deformation.tide.start"));
    const EarthOrientation earth(first, first.plusSeconds((count - 1.0) * step));
    const bool             remove = c.permanent == "remove";

    TideResult                            r;
    std::vector<SolidTide>                solid;
    std::vector<std::optional<OceanTide>> ocean;
    r.series.resize(data.points.size());
    for (std::size_t p = 0; p < data.points.size(); ++p) {
        solid.emplace_back(data.points[p].place);
        ocean.emplace_back();
        if (data.points[p].ocean) ocean.back().emplace(*data.points[p].ocean);
        r.series[p].permanent = solid.back().permanent();
    }
    for (int i = 0; i < static_cast<int>(count); ++i) {
        const SkyTime     time    = first.plusSeconds(i * step);
        const TideRaisers raisers = tideRaisers(time, earth);
        r.times.push_back(time);
        for (std::size_t p = 0; p < solid.size(); ++p) {
            TideSeries& s = r.series[p];
            s.solid.push_back(solid[p].movement(raisers));
            s.ocean.push_back(ocean[p] ? ocean[p]->movement(raisers.arguments) : Eigen::Vector3d::Zero());
            s.total.push_back(s.solid.back().total() + s.ocean.back());
            if (remove) s.total.back() -= s.permanent;
        }
    }
    const auto& up      = r.series.front().total;
    const auto  highest = std::max_element(up.begin(), up.end(), [](const Eigen::Vector3d& a, const Eigen::Vector3d& b) {
        return a.z() < b.z();
    });
    const SkyTime& at = r.times[static_cast<std::size_t>(highest - up.begin())];
    r.globe           = globeAt(at, tideRaisers(at, earth), remove);
    return r;
}

TideResult TideAnalyzer::run(const TideData& data) const
{
    TideResult r = estimate(data);
    LOKI_INFO("TideAnalyzer: " + std::to_string(data.points.size()) + " points, " + std::to_string(r.times.size())
              + " times");
    _writeProtocol(data, r);
    _writeCsv(data, r);
    return r;
}

} // namespace loki::geodesy
