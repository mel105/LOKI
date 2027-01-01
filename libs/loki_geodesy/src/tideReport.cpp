/**
 * @file tideReport.cpp
 * @brief Protocol and CSV files of TideAnalyzer.
 */
#include <loki/geodesy/tideAnalyzer.hpp>

#include "skyProtocol.hpp"

#include <loki/io/csvTable.hpp>
#include <loki/math/ellipsoid.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>

using namespace loki;
using namespace loki::geodesy::skyreport;

namespace loki::geodesy {

namespace {

constexpr double TO_MM = 1000.0;
constexpr int    EAST = 0, NORTH = 1, UP = 2;

/// Number without a minus at zero.
std::string mm(double metres, int decimals = 1)
{
    const std::string text = fixed(metres * TO_MM, decimals);
    return text.find_first_not_of("-0.") == std::string::npos ? fixed(0.0, decimals) : text;
}

/// Smallest and largest value of a component and where they are.
struct Extremes {
    double      low{0.0}, high{0.0};
    std::size_t lowAt{0}, highAt{0};

    [[nodiscard]] double range() const { return high - low; }
};

Extremes extremes(std::size_t begin, std::size_t end, const std::function<double(std::size_t)>& value)
{
    Extremes e{value(begin), value(begin), begin, begin};
    for (std::size_t i = begin; i < end; ++i) {
        const double v = value(i);
        if (v < e.low) { e.low = v; e.lowAt = i; }
        if (v > e.high) { e.high = v; e.highAt = i; }
    }
    return e;
}

/// Ranges of up in the days counted from the beginning; empty without three whole days.
std::vector<std::pair<std::size_t, double>> dailyRanges(const TideSeries& s, double stepMinutes)
{
    constexpr double      DAY_MINUTES = 1440.0;
    constexpr std::size_t LEAST_DAYS = 3, LEAST_VALUES = 12;
    const auto            in = static_cast<std::size_t>(std::round(DAY_MINUTES / stepMinutes));
    std::vector<std::pair<std::size_t, double>> out;
    if (in < LEAST_VALUES || s.total.size() / in < LEAST_DAYS) return out;
    for (std::size_t i = 0; i + in <= s.total.size(); i += in) {
        out.emplace_back(i, extremes(i, i + in, [&s](std::size_t k) { return s.total[k].z(); }).range());
    }
    return out;
}

} // namespace

void TideAnalyzer::_writeProtocol(const TideData& data, const TideResult& r) const
{
    const TideConfig& c      = m_cfg.deformation.tide;
    const bool        remove = c.permanent == "remove", ocean = !c.oceanFile.empty();
    const std::size_t count = r.times.size(), last = count - 1;
    const auto        time  = [this](const SkyTime& t) { return m_zone.text(t).substr(0, 16); };    // to minutes
    Protocol          p(m_cfg.protocolsDir, "deformation", data.dataset, "TIDES OF THE EARTH");
    p.fact("Points", c.file + ", " + std::to_string(data.points.size()));
    p.fact("From, to", time(r.times.front()) + ", " + time(r.times[last]) + " (" + m_zone.name() + "), step "
                           + fixed(c.stepMinutes, c.stepMinutes == std::floor(c.stepMinutes) ? 0 : 2) + " min");
    p.fact("Solid Earth", "Moon and Sun, IERS Conventions (2010), steps 1 and 2");
    p.fact("Ocean loading", ocean ? c.oceanFile + ", 11 tides interpolated to 342" : "not included, no file BLQ was given");
    p.fact("Permanent part", remove ? "removed, the movement is about the mean position"
                                    : "included, as in the IERS Conventions");
    if (!r.times[last].ut1Known()) {
        p.fact("UT1", "the rotation of the Earth is not measured yet, the last known value is used");
    }

    p.line("\nLARGEST MOVEMENTS [mm]\n");
    p.head({{"point", 14}, {"highest", 9}, {"when", 17}, {"lowest", 9}, {"when", 17}, {"up range", 9},
            {"north from", 11}, {"to", 8}, {"east from", 10}, {"to", 8}});
    for (std::size_t k = 0; k < data.points.size(); ++k) {
        const TideSeries& s  = r.series[k];
        const auto        of = [&](int axis) {
            return extremes(0, count, [&s, axis](std::size_t i) { return s.total[i](axis); });
        };
        const Extremes up = of(UP), north = of(NORTH), east = of(EAST);
        p.row({data.points[k].name, mm(up.high), time(r.times[up.highAt]), mm(up.low), time(r.times[up.lowAt]),
               mm(up.range()), mm(north.low), mm(north.high), mm(east.low), mm(east.high)});
    }

    p.line("\nWHAT CAUSES IT, RANGE OF THE MOVEMENT ALONE [mm]\n");
    p.head({{"point", 14}, {"direction", 10}, {"Moon", 9}, {"Sun", 9}, {"correction", 11}, {"ocean", 9},
            {"together", 9}, {"permanent part", 9}});
    const std::array<std::pair<int, const char*>, 3> axes{{{UP, "up"}, {NORTH, "north"}, {EAST, "east"}}};
    for (std::size_t k = 0; k < data.points.size(); ++k) {
        const TideSeries& s = r.series[k];
        for (const auto& [axis, name] : axes) {
            const auto range = [&](const auto& vector) {
                return mm(extremes(0, count, [&, axis = axis](std::size_t i) { return vector(i)(axis); }).range());
            };
            p.row({axis == UP ? data.points[k].name : "", name,
                   range([&s](std::size_t i) { return s.solid[i].moon; }),
                   range([&s](std::size_t i) { return s.solid[i].sun; }),
                   range([&s](std::size_t i) { return s.solid[i].frequency; }),
                   ocean ? range([&s](std::size_t i) { return s.ocean[i]; }) : "-",
                   range([&s](std::size_t i) { return s.total[i]; }), mm(s.permanent(axis))});
        }
    }
    p.line("\n  Correction: the Earth answers every tide a little differently, mainly the tide of the sidereal\n"
           "  day, because the liquid core resonates with it. The permanent part is the mean of the tide.");

    if (!dailyRanges(r.series.front(), c.stepMinutes).empty()) {
        p.line("\nSTRONG AND WEAK TIDES, RANGE OF THE MOVEMENT UP IN 24 HOURS [mm]\n");
        p.head({{"point", 14}, {"strongest", 10}, {"from", 17}, {"weakest", 10}, {"from", 17}});
        for (std::size_t k = 0; k < data.points.size(); ++k) {
            const auto days = dailyRanges(r.series[k], c.stepMinutes);
            const auto [weak, strong] = std::minmax_element(
                days.begin(), days.end(), [](const auto& a, const auto& b) { return a.second < b.second; });
            p.row({data.points[k].name, mm(strong->second), time(r.times[strong->first]), mm(weak->second),
                   time(r.times[weak->first])});
        }
    }

    if (data.points.size() > 1) {
        p.line("\nDIFFERENCE FROM " + data.points.front().name + " [mm]\n");
        p.head({{"point", 14}, {"distance [km]", 14}, {"up, largest", 12}, {"when", 17}, {"horizontal", 11},
                {"when", 17}});
        const auto      ell = loki::math::makeEllipsoid(loki::math::EllipsoidModel::WGS84);
        const EcefPoint a   = geod2ecef(data.points.front().place, ell);
        for (std::size_t k = 1; k < data.points.size(); ++k) {
            const auto difference = [&](std::size_t i) -> Eigen::Vector3d {
                return r.series[k].total[i] - r.series.front().total[i];
            };
            const EcefPoint b    = geod2ecef(data.points[k].place, ell);
            const Extremes  up   = extremes(0, count, [&](std::size_t i) { return std::abs(difference(i).z()); });
            const Extremes  side = extremes(0, count, [&](std::size_t i) { return difference(i).head<2>().norm(); });
            p.row({data.points[k].name, fixed(std::hypot(a.x - b.x, a.y - b.y, a.z - b.z) / 1000.0, 1),
                   mm(up.high), time(r.times[up.highAt]), mm(side.high), time(r.times[side.highAt])});
        }
        p.line("\n  Errors of a GNSS vector that is computed without tides. The distance is straight.");
    }
}

void TideAnalyzer::_writeCsv(const TideData& data, const TideResult& r) const
{
    const std::string base = "deformation_" + data.dataset;
    const std::size_t count = r.times.size();
    const bool        ocean = !m_cfg.deformation.tide.oceanFile.empty();
    {
        io::CsvTable             t;
        std::vector<std::string> names, times;
        std::vector<double>      mjd;
        for (const TidePoint& p : data.points) {
            for (const SkyTime& x : r.times) {
                names.push_back(p.name);
                times.push_back(m_zone.text(x));
                mjd.push_back(mjdUtc(x));
            }
        }
        t.addText("point", names);
        t.addText("time", times);
        t.add("mjd_utc", mjd);
        const std::array<std::pair<int, const char*>, 3> axes{{{UP, "up"}, {NORTH, "north"}, {EAST, "east"}}};
        const auto add = [&](const std::string& part, const auto& vector) {
            for (const auto& [axis, name] : axes) {
                std::vector<double> column;
                column.reserve(mjd.size());
                for (const TideSeries& s : r.series) {
                    for (std::size_t i = 0; i < count; ++i) column.push_back(vector(s, i)(axis) * TO_MM);
                }
                t.add(part + std::string(name) + "_mm", column);
            }
        };
        add("", [](const TideSeries& s, std::size_t i) { return s.total[i]; });
        add("moon_", [](const TideSeries& s, std::size_t i) { return s.solid[i].moon; });
        add("sun_", [](const TideSeries& s, std::size_t i) { return s.solid[i].sun; });
        add("correction_", [](const TideSeries& s, std::size_t i) { return s.solid[i].frequency; });
        if (ocean) add("ocean_", [](const TideSeries& s, std::size_t i) { return s.ocean[i]; });
        t.addText("time_zone", {m_zone.name()});
        t.addText("permanent", {m_cfg.deformation.tide.permanent});
        t.write(m_cfg.csvDir / (base + "_tide.csv"));
    }
    io::CsvTable        t;
    std::vector<double> lat, lon, up;
    for (std::size_t i = 0; i < r.globe.places.size(); ++i) {
        lat.push_back(r.globe.places[i].x());
        lon.push_back(r.globe.places[i].y());
        up.push_back(r.globe.up[i] * TO_MM);
    }
    t.add("latitude_deg", lat);
    t.add("longitude_deg", lon);
    t.add("up_mm", up);
    t.addText("time", {m_zone.text(r.globe.time) + " " + m_zone.name()});
    t.addText("highest_point", {data.points.front().name});
    t.add("moon_latitude_deg", r.globe.moon.x());
    t.add("moon_longitude_deg", r.globe.moon.y());
    t.add("sun_latitude_deg", r.globe.sun.x());
    t.add("sun_longitude_deg", r.globe.sun.y());
    t.write(m_cfg.csvDir / (base + "_globe.csv"));
}

} // namespace loki::geodesy
