#include <loki/geodesy/skyLoader.hpp>

#include "textTable.hpp"

#include <loki/core/exceptions.hpp>
#include <loki/core/logger.hpp>

#include <cmath>
#include <numbers>
#include <regex>

using namespace loki;

namespace loki::geodesy {

namespace {

constexpr double      TO_RAD   = std::numbers::pi / 180.0;
constexpr double      MJD_ZERO = 2400000.5;
constexpr std::size_t MAX_ROWS = 100000;

/// Calls make and adds the line of the file to its message.
template <typename Make>
auto located(const std::string& where, const Make& make)
{
    try {
        return make();
    } catch (const DataException& e) {
        throw ParseException(where + ": " + e.what());
    }
}

/// Whole part and decimals of a number separately, so that a Julian date keeps microseconds.
JulianDate splitNumber(const Cells& cells, const std::string& what)
{
    const double      value = cells.number(0, what);
    const std::string text  = cells.text[0];
    const std::size_t dot   = text.find('.');
    if (dot == std::string::npos || text.find_first_not_of("0123456789.") != std::string::npos) {
        return {value, 0.0};
    }
    return {std::floor(value), std::stod("0" + text.substr(dot))};
}

} // namespace

CalendarTime parseCalendar(const std::string& text, const std::string& where)
{
    static const std::regex FORMAT(
        R"((\d{4})-(\d{1,2})-(\d{1,2})(?:[ T]+(\d{1,2}):(\d{1,2})(?::(\d{1,2}(?:\.\d*)?))?)?)");
    std::smatch m;
    if (!std::regex_match(text, m, FORMAT)) {
        throw ParseException(where + ": '" + text + "' is not a date and time like 2027-06-30 14:25:07.");
    }
    const auto whole = [&m](std::size_t i) { return m[i].matched ? std::stoi(m[i]) : 0; };
    return {whole(1), whole(2), whole(3), whole(4), whole(5), m[6].matched ? std::stod(m[6]) : 0.0};
}

std::optional<double> ownUt1(const SkyConfig& cfg)
{
    return cfg.ut1 == "value" ? std::optional<double>(cfg.dut1S) : std::nullopt;
}

SkySite siteOf(const SkySiteConfig& c) { return {c.lat * TO_RAD, c.lon * TO_RAD, c.h}; }

std::vector<SkyTime> loadTimes(const SkyAppConfig& cfg)
{
    const SkyTimeConfig&        c     = cfg.sky.time;
    const std::optional<double> ut1   = ownUt1(cfg.sky);
    const TimeZone              zone(cfg.sky.timeZone);
    const bool                  local = c.scale == "local";
    const TimeScale             scale = local ? TimeScale::UTC : timeScaleFromString(c.scale);
    std::vector<SkyTime>        out;
    readLines(cfg.workspace / "INPUT" / c.file, c.delimiter[0], c.format == "gps_week" ? 2 : 1,
              [&](const Cells& cells) {
        out.push_back(located(cells.where, [&] {
            if (c.format == "calendar") {
                const CalendarTime t = parseCalendar(cells.text[0], cells.where);
                return local ? zone.toTime(t, ut1) : SkyTime(t, scale, ut1);
            }
            if (c.format == "gps_week") {
                const double week = cells.number(0, "the GPS week");
                constexpr double MAX_WEEK = 7000.0;
                if (!(week >= 0.0 && week <= MAX_WEEK) || week != std::floor(week)) {
                    throw DataException("the GPS week must be a whole number from 0 to 7000.");
                }
                return SkyTime::fromGpsWeek(static_cast<int>(week), cells.number(1, "the second of the week"), ut1);
            }
            JulianDate d = splitNumber(cells, "the Julian date");
            if (c.format == "mjd") d.day += MJD_ZERO;
            return SkyTime::fromJulianDate(d, scale, ut1);
        }));
    });
    if (out.empty()) throw DataException("No time in " + c.file + ".");
    LOKI_INFO("SkyLoader: " + std::to_string(out.size()) + " times");
    return out;
}

std::vector<SunRequest> loadSunRequests(const SkyAppConfig& cfg)
{
    const SkySunConfig&         c   = cfg.sky.sun;
    const std::optional<double> ut1 = ownUt1(cfg.sky);
    const TimeZone              zone(cfg.sky.timeZone);
    std::vector<SunRequest>     out;
    const auto                  add = [&out](SunRequest r) {
        if (out.size() == MAX_ROWS) throw DataException("More than 100000 positions of the Sun.");
        out.push_back(std::move(r));
    };
    if (c.file.empty()) {
        const SkyTime first = zone.toTime(parseCalendar(c.start, "sky.sun.start"), ut1);
        const double  span  = zone.toTime(parseCalendar(c.end, "sky.sun.end"), ut1).secondsSince(first);
        if (span < 0.0) throw DataException("sky.sun.end is before sky.sun.start.");
        const double step = 60.0 * c.stepMinutes;
        constexpr double ROUNDING = 1.0e-3;
        for (std::size_t i = 0; static_cast<double>(i) * step <= span + ROUNDING; ++i) {
            add({cfg.sky.site.name, siteOf(cfg.sky.site), first.plusSeconds(static_cast<double>(i) * step)});
        }
        return out;
    }
    enum : std::size_t { NAME, LATITUDE, LONGITUDE, HEIGHT, TIME, COLUMNS };
    readLines(cfg.workspace / "INPUT" / c.file, c.delimiter[0], COLUMNS, [&](const Cells& cells) {
        if (!cells.has(NAME) || !cells.has(TIME)) {
            throw ParseException(cells.where + ": name; latitude; longitude; height; time are expected.");
        }
        const double lat = cells.number(LATITUDE, "the latitude"), lon = cells.number(LONGITUDE, "the longitude");
        if (!(std::abs(lat) <= 90.0 && lon >= -180.0 && lon <= 360.0)) {
            throw ParseException(cells.where + ": the latitude must be in [-90, 90], the longitude in [-180, 360].");
        }
        const double h = cells.number(HEIGHT, "the height");
        if (!(h >= -500.0 && h <= 9000.0)) throw ParseException(cells.where + ": the height must be in [-500, 9000] m.");
        add({cells.text[NAME], {lat * TO_RAD, lon * TO_RAD, h},
             located(cells.where, [&] { return zone.toTime(parseCalendar(cells.text[TIME], cells.where), ut1); })});
    });
    if (out.empty()) throw DataException("No position in " + c.file + ".");
    LOKI_INFO("SkyLoader: " + std::to_string(out.size()) + " positions of the Sun");
    return out;
}

double parseAngle(const std::string& text, const std::string& unit, const std::string& where)
{
    static const std::regex DECIMAL(R"(\s*[-+]?\d+(?:\.\d*)?\s*)");
    static const std::regex DMS(R"(\s*([-+]?)(\d+)(?:[ :-]+(\d{1,2})(?:[ :-]+(\d{1,2}(?:\.\d*)?))?)?\s*)");
    constexpr double        GON = 0.9, SIXTY = 60.0;
    std::smatch             m;
    if (unit != "dms") {
        if (!std::regex_match(text, DECIMAL)) {
            throw ParseException(where + ": '" + text + "' is not an angle in " + unit + ".");
        }
        return std::stod(text) * (unit == "gon" ? GON : 1.0) * TO_RAD;
    }
    const auto part = [&m](std::size_t i) { return m[i].matched ? std::stod(m[i]) : 0.0; };
    if (!std::regex_match(text, m, DMS) || part(3) >= SIXTY || part(4) >= SIXTY) {
        throw ParseException(where + ": '" + text + "' is not an angle like 123 45 10.5.");
    }
    return (m[1] == "-" ? -1.0 : 1.0) * (part(2) + part(3) / SIXTY + part(4) / (SIXTY * SIXTY)) * TO_RAD;
}

std::vector<SunSight> loadSights(const SkyAppConfig& cfg)
{
    enum : std::size_t { TIME, FACE, EDGE, SUN, TARGET, COLUMNS };
    constexpr std::size_t       MAX_SIGHTS = 1000;      // the covariance matrix is full
    constexpr double            PI         = std::numbers::pi;
    const SkySightsConfig&      c          = cfg.sky.sights;
    const bool                  azimuth    = cfg.sky.task == "azimuth";
    const std::optional<double> ut1        = ownUt1(cfg.sky);
    const TimeZone              zone(cfg.sky.timeZone);
    std::vector<SunSight>       out;
    readLines(cfg.workspace / "INPUT" / c.file, c.delimiter[0], azimuth ? COLUMNS : COLUMNS - 1,
              [&](const Cells& cells) {
        for (std::size_t i = TIME; i < (azimuth ? COLUMNS : TARGET); ++i) {
            if (!cells.has(i)) {
                throw ParseException(cells.where + (azimuth ? ": time; face; edge; Sun; target are expected."
                                                            : ": time; face; edge; vertical reading are expected."));
            }
        }
        SunSight s;
        s.time = located(cells.where, [&] {
            return zone.toTime(parseCalendar(cells.text[TIME], cells.where), ut1).plusSeconds(c.clockCorrectionS);
        });
        if (cells.text[FACE] != "1" && cells.text[FACE] != "2") {
            throw ParseException(cells.where + ": the face must be 1 or 2.");
        }
        s.face = cells.text[FACE] == "2" ? 2 : 1;
        const std::string low = azimuth ? "left" : "lower", high = azimuth ? "right" : "upper";
        const std::string& edge = cells.text[EDGE];
        if (edge != low && edge != high && edge != "centre" && edge != "center") {
            throw ParseException(cells.where + ": the edge must be " + low + ", " + high + " or centre.");
        }
        s.edge = edge == low ? -1 : edge == high ? 1 : 0;
        s.sun  = parseAngle(cells.text[SUN], c.angleUnit, cells.where);
        if (azimuth) {
            s.target = parseAngle(cells.text[TARGET], c.angleUnit, cells.where);
        } else {
            if (c.vertical == "zenith") s.sun = PI / 2 - (s.face == 2 ? 2 * PI - s.sun : s.sun);
            if (!(s.sun >= -1.0 * TO_RAD && s.sun <= 91.0 * TO_RAD)) {
                throw ParseException(cells.where + ": the Sun would be under the horizon. Check sights.vertical, "
                                                   "sights.angle_unit and the face.");
            }
        }
        if (out.size() == MAX_SIGHTS) throw DataException("More than 1000 sights of the Sun.");
        out.push_back(s);
    });
    if (out.empty()) throw DataException("No sight of the Sun in " + c.file + ".");
    LOKI_INFO("SkyLoader: " + std::to_string(out.size()) + " sights of the Sun");
    return out;
}

} // namespace loki::geodesy
