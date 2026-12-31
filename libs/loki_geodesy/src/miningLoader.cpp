#include <loki/geodesy/miningLoader.hpp>

#include "areaTable.hpp"

#include <loki/core/exceptions.hpp>
#include <loki/core/logger.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <utility>

using namespace loki;

namespace loki::geodesy {

namespace {

constexpr double MIN_YEAR = 1000.0, MAX_YEAR = 9999.0;

std::chrono::sys_days newYear(int year)
{
    return std::chrono::sys_days(std::chrono::year(year) / std::chrono::January / 1);
}

double daysOf(int year) { return static_cast<double>((newYear(year + 1) - newYear(year)).count()); }

} // namespace

double decimalYear(const std::string& text, const std::string& where)
{
    const std::string message = where + ": '" + text + "' is not a date like 2027-06-30 or 2027.5.";
    int               y = 0, m = 0, d = 0, used = 0;
    if (std::sscanf(text.c_str(), "%4d-%2d-%2d%n", &y, &m, &d, &used) == 3
        && static_cast<std::size_t>(used) == text.size()) {
        const std::chrono::year_month_day date{std::chrono::year(y), std::chrono::month(static_cast<unsigned>(m)),
                                               std::chrono::day(static_cast<unsigned>(d))};
        if (!date.ok() || y < MIN_YEAR) throw ParseException(message);
        return y + static_cast<double>((std::chrono::sys_days(date) - newYear(y)).count()) / daysOf(y);
    }
    double      value = 0.0;
    std::size_t end   = 0;
    try {
        value = std::stod(text, &end);
    } catch (const std::exception&) {
        end = 0;
    }
    if (end == 0 || end != text.size() || !(value >= MIN_YEAR && value < MAX_YEAR)) {
        throw ParseException(message);
    }
    return value;
}

std::string dateText(double year)
{
    const int  y    = static_cast<int>(std::floor(year));
    const auto days = static_cast<int>(std::lround((year - y) * daysOf(y)));
    const std::chrono::year_month_day date(newYear(y) + std::chrono::days(days));
    std::string                       out(32, '\0');
    const int                         size = std::snprintf(out.data(), out.size(), "%04d-%02u-%02u",
        static_cast<int>(date.year()), static_cast<unsigned>(date.month()), static_cast<unsigned>(date.day()));
    out.resize(static_cast<std::size_t>(std::max(0, size)));
    return out;
}

MiningData loadMining(const DeformationAppConfig& cfg)
{
    enum : std::size_t { THICKNESS, DEPTH, START, END, FACTOR };
    const MiningConfig&            c     = cfg.deformation.mining;
    const std::filesystem::path    input = cfg.workspace / "INPUT";
    const std::vector<std::string> columns{"the thickness", "the depth", "the start", "the end",
                                           "the subsidence factor"};
    MiningData                     out;
    out.dataset           = std::filesystem::path(c.file).stem().string();
    std::size_t withTime  = 0;
    for (NamedArea& area : readAreas(input / c.file, c.delimiter[0], columns, false)) {
        MinedPanel   p;
        const Cells& v = area.values;
        p.name      = area.name;
        p.vertices  = std::move(area.vertices);
        p.thickness = v.number(THICKNESS, columns[THICKNESS] + " of '" + p.name + "'");
        p.depth     = v.number(DEPTH, columns[DEPTH] + " of '" + p.name + "'");
        p.factor    = v.has(FACTOR) ? v.number(FACTOR, columns[FACTOR]) : c.subsidenceFactor;
        if (v.has(START)) {
            ++withTime;
            p.start = decimalYear(v.text[START], v.where);
            p.end   = v.has(END) ? decimalYear(v.text[END], v.where) : p.start;
        } else if (v.has(END)) {
            throw DataException(v.where + ": the panel '" + p.name + "' has an end, but no start.");
        }
        out.panels.push_back(std::move(p));
    }
    if (withTime != 0 && withTime != out.panels.size()) {
        throw DataException("Some panels have no start of mining. Give it to all of them, or to none.");
    }
    out.timed = withTime != 0;
    if (!out.timed && !c.dates.empty()) {
        throw DataException("deformation.mining.dates need the start of mining in the file with panels.");
    }
    for (const std::string& date : c.dates) {
        out.dates.push_back(decimalYear(date, "deformation.mining.dates"));
    }
    std::sort(out.dates.begin(), out.dates.end());
    out.dates.erase(std::unique(out.dates.begin(), out.dates.end()), out.dates.end());
    if (!c.pointsFile.empty()) {
        NamedPoints p = readPoints(input / c.pointsFile, c.delimiter[0], false);
        out.ids    = std::move(p.ids);
        out.points = std::move(p.points);
    }
    LOKI_INFO("MiningLoader: " + std::to_string(out.panels.size()) + " panels, "
              + std::to_string(out.ids.size()) + " points");
    return out;
}

} // namespace loki::geodesy
