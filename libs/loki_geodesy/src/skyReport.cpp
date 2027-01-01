/**
 * @file skyReport.cpp
 * @brief Protocols and CSV files of SkyAnalyzer.
 */
#include <loki/geodesy/skyAnalyzer.hpp>

#include "reportFormat.hpp"

#include <loki/core/exceptions.hpp>
#include <loki/core/logger.hpp>
#include <loki/io/csvTable.hpp>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iomanip>
#include <limits>
#include <numbers>

using namespace loki;
using namespace loki::geodesyreport;

namespace loki::geodesy {

namespace {

constexpr double PI        = std::numbers::pi;
constexpr double TO_DEG    = 180.0 / PI;
constexpr double TO_ARCSEC = 3600.0 * TO_DEG;
constexpr double MJD_ZERO  = 2400000.5;
constexpr double HOUR = 3600.0, DAY = 86400.0, MINUTE = 60.0;
constexpr double NONE      = std::numeric_limits<double>::quiet_NaN();
constexpr std::size_t WIDTH    = 130;
constexpr std::size_t MAX_ROWS = 2000;      // of a table in a protocol

double mjdUtc(const SkyTime& t)
{
    const JulianDate d = t.julianDate(TimeScale::UTC);
    return (d.day - MJD_ZERO) + d.fraction;
}

/// Protocol with the title and the line under the columns.
class Protocol {
public:
    Protocol(const std::filesystem::path& dir, const std::string& dataset, const std::string& title)
        : m_path(dir / ("sky_" + dataset + "_protocol.txt"))
    {
        std::filesystem::create_directories(dir);
        m_file.open(m_path);
        if (!m_file.is_open()) throw IoException("SkyAnalyzer: cannot write " + m_path.string());
        m_file << std::left << m_rule << "\n  LOKI SKY PROTOCOL -- " << title << "\n" << m_rule << "\n";
    }
    ~Protocol()
    {
        m_file << "\n" << m_rule << "\n";
        LOKI_INFO("SkyAnalyzer: protocol written to " + m_path.string());
    }
    Protocol(const Protocol&)            = delete;
    Protocol& operator=(const Protocol&) = delete;

    void fact(const std::string& name, const std::string& value)
    {
        m_file << "  " << std::setw(20) << name << " : " << value << "\n";
    }
    void line(const std::string& text = "") { m_file << text << "\n"; }

    /// Head of a table; the widths stay for the next rows.
    void head(const std::vector<std::pair<std::string, int>>& columns)
    {
        m_widths.clear();
        std::vector<std::string> names;
        for (const auto& [name, width] : columns) {
            names.push_back(name);
            m_widths.push_back(width);
        }
        row(names);
        m_file << "  " << std::string(WIDTH - 2, '-') << "\n";
    }
    void row(const std::vector<std::string>& cells)
    {
        m_file << "  ";
        for (std::size_t i = 0; i < cells.size(); ++i) {
            if (i + 1 < cells.size()) m_file << std::setw(m_widths[i]) << cells[i] << " ";
            else m_file << cells[i];
        }
        m_file << "\n";
    }

private:
    std::filesystem::path m_path;
    std::ofstream         m_file;
    std::string           m_rule = std::string(WIDTH, '=');
    std::vector<int>      m_widths;
};

std::string degrees(double rad, int decimals) { return fixed(rad * TO_DEG, decimals); }

std::string siteText(const SkySiteConfig& s)
{
    return s.name + ", latitude " + fixed(s.lat, 6) + ", longitude " + fixed(s.lon, 6) + " deg, height "
           + fixed(s.h, 1) + " m";
}

/// Where UT1 - UTC comes from.
std::string ut1Text(const SkyConfig& c, bool known)
{
    if (c.ut1 == "value") return "UT1 - UTC = " + fixed(c.dut1S, 4) + " s from the config";
    return known ? "table of the IERS, error below 0.01 s"
                 : "table of the IERS; after its end the last value is kept. An error of 0.1 s turns the Sun by 1.5 arcsec";
}

/// Time of the clock on the given date, "23:59:07"; another date is marked with the sign of the day.
std::string clockText(const std::optional<SkyTime>& t, const CalendarTime& date, const TimeZone& zone, int decimals)
{
    if (!t) return "-";
    const std::string text = zone.text(*t, decimals);
    const int         day  = zone.calendar(*t, decimals).day;
    return text.substr(text.find(' ') + 1) + (day == date.day ? "" : " *");
}

/// Hours from the local midnight of the date, NaN without the time. Summer time is included.
double clockHours(const std::optional<SkyTime>& t, const CalendarTime& date, const TimeZone& zone)
{
    if (!t) return NONE;
    const SkyTime midnight({date.year, date.month, date.day, 0, 0, 0.0}, TimeScale::UTC);
    return (t->secondsSince(midnight) + zone.offset(*t)) / HOUR;
}

std::string dateText(const CalendarTime& d)
{
    return SkyTime(d, TimeScale::UTC).text(TimeScale::UTC, 0).substr(0, 10);
}

std::string lengthText(double seconds)
{
    const long minutes = std::lround(seconds / MINUTE);
    std::string m = std::to_string(minutes % 60);
    return std::to_string(minutes / 60) + " h " + (m.size() < 2 ? "0" : "") + m + " min";
}

} // namespace

// ---- task time -------------------------------------------------------------------------

void SkyAnalyzer::_writeTimes(const std::vector<SkyTime>& times) const
{
    const SkyConfig&  c       = m_cfg.sky;
    const std::string dataset = _dataset(c.time.file);
    const double      lon     = siteOf(c.site).longitude;
    const bool        known   = std::all_of(times.begin(), times.end(), [](const SkyTime& t) { return t.ut1Known(); });
    {
        Protocol p(m_cfg.protocolsDir, dataset, "TIME SCALES");
        p.fact("Input", c.time.file + ", " + c.time.format + ", "
                            + (c.time.format == "gps_week" ? std::string("gps") : c.time.scale));
        p.fact("Local time", m_zone.name());
        p.fact("UT1", ut1Text(c, known));
        p.fact("Sidereal time", "IAU 2006, nutation 2000A; local one for the longitude " + fixed(c.site.lon, 6) + " deg");
        p.line("\n  UTC  civil time of the meridian of Greenwich, with leap seconds");
        p.line("  UT1  rotation of the Earth; UTC is kept within 0.9 s of it");
        p.line("  TAI  atomic time without leap seconds");
        p.line("  TT   time of ephemerides, TAI + 32.184 s");
        p.line("  GPS  time of the GPS system, TAI - 19 s");
        for (std::size_t i = 0; i < std::min(times.size(), MAX_ROWS); ++i) {
            const SkyTime& t = times[i];
            p.line("\nTIME " + std::to_string(i + 1) + "\n");
            p.fact("UTC", t.text(TimeScale::UTC, 6));
            p.fact("Local time", m_zone.text(t, 6));
            p.fact("UT1", t.text(TimeScale::UT1, 6));
            p.fact("TAI", t.text(TimeScale::TAI, 6));
            p.fact("TT", t.text(TimeScale::TT, 6));
            p.fact("GPS", t.text(TimeScale::GPS, 6));
            p.fact("GPS week, second", std::to_string(t.gpsWeek()) + ", " + fixed(t.gpsSecondOfWeek(), 6));
            p.fact("Day of the year", std::to_string(t.dayOfYear()));
            p.fact("Julian date UTC", fixed(t.julianDate(TimeScale::UTC).total(), 8));
            p.fact("MJD UTC", fixed(mjdUtc(t), 9));
            p.fact("Julian date TT", fixed(t.julianDate(TimeScale::TT).total(), 8));
            p.fact("UT1 - UTC", fixed(t.ut1MinusUtc(), 4) + " s" + (t.ut1Known() ? "" : ", estimate"));
            p.fact("TAI - UTC", fixed(t.taiMinusUtc(), 0) + " s");
            p.fact("Sidereal Greenwich", hourText(t.meanSiderealTime(), 4) + " mean, "
                                             + hourText(t.apparentSiderealTime(), 4) + " apparent");
            p.fact("Sidereal local", hourText(t.meanSiderealTime() + lon, 4) + " mean, "
                                         + hourText(t.apparentSiderealTime() + lon, 4) + " apparent");
        }
        if (times.size() > MAX_ROWS) p.line("\n  The other times are in the CSV file.");
    }

    loki::io::CsvTable t;
    const auto texts = [&](const std::string& name, const std::function<std::string(const SkyTime&)>& value) {
        std::vector<std::string> column;
        for (const SkyTime& x : times) column.push_back(value(x));
        t.addText(name, column);
    };
    const auto numbers = [&](const std::string& name, const std::function<double(const SkyTime&)>& value) {
        std::vector<double> column;
        for (const SkyTime& x : times) column.push_back(value(x));
        t.add(name, column);
    };
    texts("utc", [](const SkyTime& x) { return x.text(TimeScale::UTC, 6); });
    texts("local", [&](const SkyTime& x) { return m_zone.text(x, 6); });
    texts("ut1", [](const SkyTime& x) { return x.text(TimeScale::UT1, 6); });
    texts("tai", [](const SkyTime& x) { return x.text(TimeScale::TAI, 6); });
    texts("tt", [](const SkyTime& x) { return x.text(TimeScale::TT, 6); });
    texts("gps", [](const SkyTime& x) { return x.text(TimeScale::GPS, 6); });
    numbers("gps_week", [](const SkyTime& x) { return x.gpsWeek(); });
    numbers("gps_second", [](const SkyTime& x) { return x.gpsSecondOfWeek(); });
    numbers("day_of_year", [](const SkyTime& x) { return x.dayOfYear(); });
    texts("jd_utc", [](const SkyTime& x) { return fixed(x.julianDate(TimeScale::UTC).total(), 8); });
    texts("mjd_utc", [](const SkyTime& x) { return fixed(mjdUtc(x), 9); });
    texts("jd_tt", [](const SkyTime& x) { return fixed(x.julianDate(TimeScale::TT).total(), 8); });
    numbers("ut1_minus_utc_s", [](const SkyTime& x) { return x.ut1MinusUtc(); });
    numbers("ut1_known", [](const SkyTime& x) { return x.ut1Known() ? 1.0 : 0.0; });
    numbers("tai_minus_utc_s", [](const SkyTime& x) { return x.taiMinusUtc(); });
    texts("gmst", [](const SkyTime& x) { return hourText(x.meanSiderealTime(), 6); });
    texts("gast", [](const SkyTime& x) { return hourText(x.apparentSiderealTime(), 6); });
    texts("local_sidereal", [&](const SkyTime& x) { return hourText(x.apparentSiderealTime() + lon, 6); });
    t.write(m_cfg.csvDir / ("sky_" + dataset + "_times.csv"));

    // History of UT1 for the plot: every 10 days as long as it was measured.
    constexpr double    STEP = 10.0;
    std::vector<double> mjd, ut1, own, ownUt1Values, ownKnown;
    for (SkyTime x({1972, 1, 2, 0, 0, 0.0}, TimeScale::UTC); x.ut1Known(); x = x.plusSeconds(STEP * DAY)) {
        mjd.push_back(mjdUtc(x));
        ut1.push_back(x.ut1MinusUtc());
    }
    for (const SkyTime& x : times) {
        own.push_back(mjdUtc(x));
        ownUt1Values.push_back(x.ut1MinusUtc());
        ownKnown.push_back(x.ut1Known() ? 1.0 : 0.0);
    }
    loki::io::CsvTable h;
    h.add("mjd", mjd);
    h.add("ut1_minus_utc_s", ut1);
    h.add("time_mjd", own);
    h.add("time_ut1_minus_utc_s", ownUt1Values);
    h.add("time_known", ownKnown);
    h.write(m_cfg.csvDir / ("sky_" + dataset + "_ut1.csv"));
}

// ---- task sun --------------------------------------------------------------------------

void SkyAnalyzer::_writeSun(const std::vector<SunRequest>& q, const std::vector<SunReport>& r) const
{
    const SkyConfig&  c       = m_cfg.sky;
    const std::string dataset = _dataset(c.sun.file);
    const bool        known   = std::all_of(q.begin(), q.end(), [](const SunRequest& x) { return x.time.ut1Known(); });
    const std::size_t shown   = std::min(q.size(), MAX_ROWS);
    {
        Protocol p(m_cfg.protocolsDir, dataset, "POSITION OF THE SUN");
        p.fact("Input", c.sun.file.empty() ? siteText(c.site) : c.sun.file);
        p.fact("Local time", m_zone.name());
        p.fact("UT1", ut1Text(c, known));
        p.fact("Air", (c.atmosphere.pressureHpa > 0.0 ? fixed(c.atmosphere.pressureHpa, 1) + " hPa"
                                                      : std::string("standard pressure at the height of the place"))
                          + ", " + fixed(c.atmosphere.temperatureC, 1) + " C, humidity "
                          + fixed(100.0 * c.atmosphere.humidity, 0) + " %");
        p.line("\nIN THE SKY OF THE PLACE, CENTRE OF THE SUN");
        p.line("  Azimuth from the north clockwise. Seen = with the refraction of the air. Rates: how much the Sun moves in");
        p.line("  one second of time. Shadow: length of the shadow of a vertical pole 1 m high.\n");
        p.head({{"place", 16}, {"local time", 21}, {"azimuth [deg]", 14}, {"elevation [deg]", 16}, {"seen [deg]", 11},
                {"az. rate [\"/s]", 15}, {"el. rate [\"/s]", 15}, {"shadow [m]", 10}});
        for (std::size_t i = 0; i < shown; ++i) {
            const SunReport& s = r[i];
            p.row({q[i].name, m_zone.text(q[i].time, 1), degrees(s.sky.azimuth, 5), degrees(s.sky.elevation, 5),
                   degrees(s.seenElevation, 5), fixed(s.azimuthRate * TO_ARCSEC, 2), fixed(s.elevationRate * TO_ARCSEC, 2),
                   s.seenElevation > 0.0 ? fixed(1.0 / std::tan(s.seenElevation), 3) : "-"});
        }
        p.line("\nFROM THE CENTRE OF THE EARTH, TRUE EQUATOR AND EQUINOX OF DATE");
        p.line("  Equation of time = sundial minus mean solar time.\n");
        p.head({{"place", 16}, {"local time", 21}, {"right ascension", 16}, {"declination [deg]", 18},
                {"distance [au]", 14}, {"radius [']", 11}, {"hour angle [deg]", 17}, {"eq. of time [min]", 10}});
        for (std::size_t i = 0; i < shown; ++i) {
            const SunReport& s = r[i];
            p.row({q[i].name, m_zone.text(q[i].time, 1), hourText(s.coordinates.rightAscension, 2),
                   degrees(s.coordinates.declination, 5), fixed(s.coordinates.distanceAu, 7),
                   fixed(s.sky.semidiameter * TO_DEG * 60.0, 3), degrees(s.sky.hourAngle, 5),
                   fixed(s.coordinates.equationOfTime / MINUTE, 3)});
        }
        if (q.size() > shown) p.line("\n  The other positions are in the CSV file.");
        p.line("\n  The direction to the Sun is accurate to about 0.6 arcsec without errors of the place and time: the motion");
        p.line("  of the pole is not included. One second of time is up to 15 arcsec, near the zenith much more in the azimuth.");
    }

    loki::io::CsvTable t;
    std::vector<std::string> names, local;
    for (const SunRequest& x : q) {
        names.push_back(x.name);
        local.push_back(m_zone.text(x.time, 3));
    }
    t.addText("place", names);
    t.addText("local", local);
    const auto numbers = [&](const std::string& name, const std::function<double(std::size_t)>& value) {
        std::vector<double> column;
        for (std::size_t i = 0; i < q.size(); ++i) column.push_back(value(i));
        t.add(name, column);
    };
    // Time of the local clock, for the axis of the plot.
    numbers("mjd_local", [&](std::size_t i) { return mjdUtc(q[i].time) + m_zone.offset(q[i].time) / DAY; });
    numbers("mjd_utc", [&](std::size_t i) { return mjdUtc(q[i].time); });
    numbers("latitude_deg", [&](std::size_t i) { return q[i].site.latitude * TO_DEG; });
    numbers("longitude_deg", [&](std::size_t i) { return q[i].site.longitude * TO_DEG; });
    numbers("height_m", [&](std::size_t i) { return q[i].site.height; });
    numbers("azimuth_deg", [&](std::size_t i) { return r[i].sky.azimuth * TO_DEG; });
    numbers("elevation_deg", [&](std::size_t i) { return r[i].sky.elevation * TO_DEG; });
    numbers("seen_elevation_deg", [&](std::size_t i) { return r[i].seenElevation * TO_DEG; });
    numbers("azimuth_rate_arcsec_s", [&](std::size_t i) { return r[i].azimuthRate * TO_ARCSEC; });
    numbers("elevation_rate_arcsec_s", [&](std::size_t i) { return r[i].elevationRate * TO_ARCSEC; });
    numbers("shadow_m", [&](std::size_t i) {
        return r[i].seenElevation > 0.0 ? 1.0 / std::tan(r[i].seenElevation) : NONE;
    });
    numbers("hour_angle_deg", [&](std::size_t i) { return r[i].sky.hourAngle * TO_DEG; });
    numbers("semidiameter_arcmin", [&](std::size_t i) { return r[i].sky.semidiameter * TO_DEG * 60.0; });
    numbers("right_ascension_deg", [&](std::size_t i) { return r[i].coordinates.rightAscension * TO_DEG; });
    numbers("declination_deg", [&](std::size_t i) { return r[i].coordinates.declination * TO_DEG; });
    numbers("distance_au", [&](std::size_t i) { return r[i].coordinates.distanceAu; });
    numbers("equation_of_time_min", [&](std::size_t i) { return r[i].coordinates.equationOfTime / MINUTE; });
    t.write(m_cfg.csvDir / ("sky_" + dataset + "_sun.csv"));
}

// ---- task daylight ---------------------------------------------------------------------

void SkyAnalyzer::_writeDaylight(const DaylightResult& r) const
{
    constexpr const char* SEASONS[] = {"spring (March equinox)", "summer (June solstice)",
                                       "autumn (September equinox)", "winter (December solstice)"};
    const SkyConfig&  c       = m_cfg.sky;
    const std::string dataset = _dataset("");
    const bool        known   = std::all_of(r.days.begin(), r.days.end(), [](const SunDay& d) { return d.noon.ut1Known(); });
    const auto season = [](const SkyTime& t) { return static_cast<std::size_t>(t.calendar(TimeScale::UTC).month / 3 - 1); };
    {
        Protocol p(m_cfg.protocolsDir, dataset, "SUNRISE AND SUNSET");
        p.fact("Place", siteText(c.site));
        p.fact("Days", dateText(r.days.front().date) + " to " + dateText(r.days.back().date));
        p.fact("Local time", m_zone.name() + (c.timeZone.size() == 3 && c.timeZone != "UTC" ? ", with summer time" : ""));
        p.fact("UT1", ut1Text(c, known));
        p.fact("Horizon", fixed(c.daylight.horizonDeg, 2) + " deg");
        const auto byLength = [](const SunDay& a, const SunDay& b) { return a.length < b.length; };
        const SunDay& shortest = *std::min_element(r.days.begin(), r.days.end(), byLength);
        const SunDay& longest  = *std::max_element(r.days.begin(), r.days.end(), byLength);
        p.fact("Shortest day", dateText(shortest.date) + ", " + lengthText(shortest.length));
        p.fact("Longest day", dateText(longest.date) + ", " + lengthText(longest.length));
        if (!r.seasons.empty()) {
            p.line("\nBEGINNING OF THE SEASONS, LOCAL TIME (names of the northern hemisphere)\n");
            for (const SkyTime& t : r.seasons) p.line("  " + m_zone.text(t) + "  " + SEASONS[season(t)]);
        }
        p.line("\nDAYS");
        p.line("  Sunrise and sunset: the upper edge of the Sun on the horizon, the air lifts it by 34'. Dawn and dusk: the");
        p.line("  centre of the Sun 6 deg (civil), 12 deg (nautical) and 18 deg (astronomical) under the horizon. - = it does");
        p.line("  not happen that day, * = on the neighbouring date. Noon: the Sun on the meridian. In CSV are all columns.\n");
        p.head({{"date", 11}, {"astr. dawn", 11}, {"civil dawn", 11}, {"sunrise", 10}, {"noon", 10}, {"sunset", 10},
                {"civil dusk", 11}, {"astr. dusk", 11}, {"length", 12}, {"elev. [deg]", 11}, {"eq. of time [min]", 10}});
        for (const SunDay& d : r.days) {
            const auto at = [&](const std::optional<SkyTime>& t) { return clockText(t, d.date, m_zone, 0); };
            p.row({dateText(d.date), at(d.astronomical.morning), at(d.civil.morning), at(d.sun.morning), at(d.noon),
                   at(d.sun.evening), at(d.civil.evening), at(d.astronomical.evening), lengthText(d.length),
                   degrees(d.noonElevation, 3), fixed(d.equationOfTime / MINUTE, 2)});
        }
        p.line("\n  The air near the horizon changes, so the real sunrise can differ by minutes.");
    }

    const std::string  base = "sky_" + dataset + "_";
    loki::io::CsvTable t;
    std::vector<std::string> dates;
    for (const SunDay& d : r.days) dates.push_back(dateText(d.date));
    t.addText("date", dates);
    const auto numbers = [&](const std::string& name, const std::function<double(const SunDay&)>& value) {
        std::vector<double> column;
        for (const SunDay& d : r.days) column.push_back(value(d));
        t.add(name, column);
    };
    const auto crossing = [&](const std::string& morning, const std::string& evening, SunCrossing SunDay::*which) {
        numbers(morning, [&, which](const SunDay& d) { return clockHours((d.*which).morning, d.date, m_zone); });
        numbers(evening, [&, which](const SunDay& d) { return clockHours((d.*which).evening, d.date, m_zone); });
    };
    numbers("mjd", [](const SunDay& d) { return mjdUtc(SkyTime(d.date, TimeScale::UTC)); });
    crossing("sunrise_h", "sunset_h", &SunDay::sun);
    numbers("noon_h", [&](const SunDay& d) { return clockHours(d.noon, d.date, m_zone); });
    crossing("civil_dawn_h", "civil_dusk_h", &SunDay::civil);
    crossing("nautical_dawn_h", "nautical_dusk_h", &SunDay::nautical);
    crossing("astronomical_dawn_h", "astronomical_dusk_h", &SunDay::astronomical);
    numbers("length_h", [](const SunDay& d) { return d.length / HOUR; });
    numbers("noon_elevation_deg", [](const SunDay& d) { return d.noonElevation * TO_DEG; });
    numbers("declination_deg", [](const SunDay& d) { return d.declination * TO_DEG; });
    numbers("equation_of_time_min", [](const SunDay& d) { return d.equationOfTime / MINUTE; });
    numbers("sunrise_azimuth_deg", [](const SunDay& d) { return d.riseAzimuth * TO_DEG; });
    numbers("sunset_azimuth_deg", [](const SunDay& d) { return d.setAzimuth * TO_DEG; });
    std::vector<std::string> names, when;
    for (const SkyTime& s : r.seasons) {
        names.push_back(SEASONS[season(s)]);
        when.push_back(m_zone.text(s));
    }
    t.addText("season", names);
    t.addText("season_local", when);
    t.addText("time_zone", {m_zone.name()});
    t.write(m_cfg.csvDir / (base + "days.csv"));

    loki::io::CsvTable       paths;
    std::vector<std::string> kinds, lines;
    std::vector<double>      azimuth, elevation;
    for (const SunPathPoint& x : r.paths) {
        kinds.push_back(x.hour ? "hour" : "day");
        lines.push_back(x.line);
        azimuth.push_back(x.azimuth * TO_DEG);
        elevation.push_back(x.elevation * TO_DEG);
    }
    paths.addText("kind", kinds);
    paths.addText("line", lines);
    paths.add("azimuth_deg", azimuth);
    paths.add("elevation_deg", elevation);
    paths.add("latitude_deg", c.site.lat);
    paths.add("year", r.days.front().date.year);
    paths.write(m_cfg.csvDir / (base + "paths.csv"));
}

} // namespace loki::geodesy
