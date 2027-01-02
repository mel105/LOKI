#include <loki/gnss/weatherGrid.hpp>

#include <loki/core/exceptions.hpp>

#include <algorithm>
#include <cmath>
#include <map>
#include <utility>

using namespace loki;

namespace loki::gnss {

namespace {

constexpr int    GEOPOTENTIAL = 129, TEMPERATURE = 130, HUMIDITY = 133;
constexpr double G0 = 9.80665;
constexpr double SAME_DEG = 1.0e-4;

bool sameGrid(const GribField& a, const GribField& b)
{
    return a.rows == b.rows && a.columns == b.columns && std::abs(a.northDeg - b.northDeg) < SAME_DEG
        && std::abs(a.westDeg - b.westDeg) < SAME_DEG && std::abs(a.latStepDeg - b.latStepDeg) < SAME_DEG
        && std::abs(a.lonStepDeg - b.lonStepDeg) < SAME_DEG;
}

} // namespace

WeatherGrid::WeatherGrid(const std::filesystem::path& levels, const std::filesystem::path& ground)
{
    std::map<long long, std::map<double, Level, std::greater<>>> byTime;
    std::map<long long, GpsTime>                                 times;
    for (auto& f : readGrib(levels)) {
        if (f.surface || (f.parameter != GEOPOTENTIAL && f.parameter != TEMPERATURE && f.parameter != HUMIDITY)) continue;
        if (m_shape.rows == 0) {
            m_shape = f;
            m_shape.values.clear();
        }
        if (!sameGrid(f, m_shape)) throw DataException("The fields have different grids: " + levels.string());
        if (std::any_of(f.values.begin(), f.values.end(), [](double v) { return !std::isfinite(v); }))
            throw DataException("A field has points without a value: " + levels.string());
        const long long key = std::llround(f.time.totalSeconds());
        times[key]          = f.time;
        Level& l            = byTime[key][f.levelHpa];
        l.pressureHpa       = f.levelHpa;
        (f.parameter == GEOPOTENTIAL ? l.height : f.parameter == TEMPERATURE ? l.temperature : l.humidity) = std::move(f);
    }
    if (byTime.empty())
        throw DataException("No geopotential, temperature and specific humidity on pressure levels in " + levels.string());
    for (auto& [key, atTime] : byTime) {
        m_times.push_back(times[key]);
        m_levels.emplace_back();
        for (auto& [pressure, l] : atTime) {
            if (l.height.rows == 0 || l.temperature.rows == 0 || l.humidity.rows == 0)
                throw DataException("Geopotential, temperature or specific humidity is missing on a level in "
                                    + levels.string());
            for (double& v : l.height.values) v /= G0;
            for (double& v : l.humidity.values) v = std::max(0.0, v);
            m_levels.back().push_back(std::move(l));
        }
    }
    if (!ground.empty()) {
        for (auto& f : readGrib(ground)) {
            if (!f.surface || f.parameter != GEOPOTENTIAL) continue;
            if (!sameGrid(f, m_shape)) throw DataException("The terrain has another grid: " + ground.string());
            m_ground = std::move(f);
            break;
        }
        if (!m_ground) throw DataException("No geopotential of the ground in " + ground.string());
    }
}

bool WeatherGrid::covers(double latDeg, double lonDeg) const
{
    return latDeg <= northDeg() + SAME_DEG && latDeg >= southDeg() - SAME_DEG && lonDeg >= westDeg() - SAME_DEG
        && lonDeg <= eastDeg() + SAME_DEG;
}

double WeatherGrid::_interpolate(const GribField& f, double latDeg, double lonDeg) const
{
    const double y = std::clamp((f.northDeg - latDeg) / f.latStepDeg, 0.0, f.rows - 1.0);
    const double x = std::clamp((lonDeg - f.westDeg) / f.lonStepDeg, 0.0, f.columns - 1.0);
    const int    i = std::min(static_cast<int>(y), f.rows - 2), j = std::min(static_cast<int>(x), f.columns - 2);
    const double v = y - i, u = x - j;
    return (1.0 - v) * ((1.0 - u) * f.at(i, j) + u * f.at(i, j + 1)) + v * ((1.0 - u) * f.at(i + 1, j) + u * f.at(i + 1, j + 1));
}

WeatherEpoch WeatherGrid::profile(std::size_t time, double latDeg, double lonDeg) const
{
    if (!covers(latDeg, lonDeg)) throw DataException("The place is outside of the weather model.");
    WeatherEpoch e;
    e.time = m_times.at(time);
    for (const auto& l : m_levels[time])
        e.levels.push_back({l.pressureHpa, _interpolate(l.height, latDeg, lonDeg),
                            _interpolate(l.temperature, latDeg, lonDeg), _interpolate(l.humidity, latDeg, lonDeg)});
    return e;
}

std::optional<double> WeatherGrid::terrainM(double latDeg, double lonDeg) const
{
    if (!m_ground || !covers(latDeg, lonDeg)) return std::nullopt;
    return _interpolate(*m_ground, latDeg, lonDeg) / G0;
}

} // namespace loki::gnss
