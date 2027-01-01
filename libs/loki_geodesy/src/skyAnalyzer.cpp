#include <loki/geodesy/skyAnalyzer.hpp>

#include <loki/core/exceptions.hpp>
#include <loki/core/logger.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <filesystem>
#include <numbers>

using namespace loki;

namespace loki::geodesy {

namespace {

constexpr double TWO_PI = 2.0 * std::numbers::pi;
constexpr double DAY    = 86400.0, HOUR = 3600.0, MINUTE = 60.0;
constexpr double RATE_STEP = 10.0;      // s

Atmosphere airOf(const SkyAtmosphereConfig& c) { return {c.pressureHpa, c.temperatureC, c.humidity}; }

/// Warning that UT1 is only an estimate after the end of the table.
void tellUt1(const std::vector<SkyTime>& times)
{
    if (std::any_of(times.begin(), times.end(), [](const SkyTime& t) { return !t.ut1Known(); })) {
        LOKI_INFO("SkyAnalyzer: UT1 - UTC is not measured yet for some times, the last known value is used.");
    }
}

SightAccuracy accuracyOf(const SkySightsConfig& c)
{
    constexpr double ARCSEC = std::numbers::pi / (180.0 * 3600.0);
    return {c.sigmaReadingArcsec * ARCSEC, c.sigmaTimeS, c.sigmaClockS, c.sigmaLevelArcsec * ARCSEC,
            c.sigmaInstrumentArcsec * ARCSEC, c.sigmaSiteM, c.refractionError};
}

std::vector<SkyTime> timesOf(const std::vector<SunSight>& sights)
{
    std::vector<SkyTime> out;
    for (const SunSight& s : sights) out.push_back(s.time);
    return out;
}

/// Messages about the result of both tasks.
void tellAdjustment(const SightAdjustment& a)
{
    const auto left = std::count_if(a.sights.begin(), a.sights.end(), [](const SightResidual& r) { return !r.used; });
    if (left > 0) LOKI_WARNING("SkyAnalyzer: sights left out as gross errors: " + std::to_string(left));
    if (a.varianceFactor > 1.0) {
        LOKI_WARNING("SkyAnalyzer: the sights differ more than their accuracy allows, the accuracy of the result was "
                     "made worse accordingly.");
    }
}

/// Diagram of the paths of the Sun in one year.
std::vector<SunPathPoint> sunPaths(int year, const SkySite& site, const TimeZone& zone, const Atmosphere& air,
                                   std::optional<double> ut1)
{
    constexpr const char* MONTHS[] = {"21 Jan", "21 Feb", "21 Mar", "21 Apr", "21 May", "21 Jun"};
    constexpr int         LINE_DAY = 21, HOUR_STEP = 5, DAYS = 366;
    // Midnight of the clock without summer time.
    const auto midnight = [&](int month, int day) {
        return SkyTime({year, month, day, 0, 0, 0.0}, TimeScale::UTC, ut1).plusSeconds(-zone.standardOffset());
    };
    const SkyTime      begin = midnight(1, 1);
    const SunEphemeris sun(begin, begin.plusSeconds((DAYS + 1) * DAY));
    std::vector<SunPathPoint> out;
    const auto add = [&](const std::string& line, bool hour, const SkyTime& t) {
        const SunInSky s = sun.inSky(t, site);
        out.push_back({line, hour, s.azimuth, apparentElevation(s.elevation, air, site.latitude, site.height)});
    };
    const auto day = [&](const std::string& line, const SkyTime& start) {
        for (double s = 0.0; s <= DAY; s += 10.0 * MINUTE) add(line, false, start.plusSeconds(s));
    };
    for (int m = 1; m <= 6; ++m) day(MONTHS[m - 1], midnight(m, LINE_DAY));
    day("21 Dec", midnight(12, LINE_DAY));
    for (int h = 0; h < 24; ++h) {
        for (int d = 0; d <= DAYS; d += HOUR_STEP) {
            add(std::to_string(h) + " h", true, begin.plusSeconds(d * DAY + h * HOUR));
        }
    }
    return out;
}

} // namespace

SkyAnalyzer::SkyAnalyzer(const SkyAppConfig& cfg) : m_cfg(cfg), m_zone(cfg.sky.timeZone) {}

void SkyAnalyzer::run() const
{
    if (m_cfg.sky.task == "time") runTimes(loadTimes(m_cfg));
    else if (m_cfg.sky.task == "sun") runSun(loadSunRequests(m_cfg));
    else if (m_cfg.sky.task == "azimuth") runAzimuth(loadSights(m_cfg));
    else if (m_cfg.sky.task == "position") runPosition(loadSights(m_cfg));
    else runDaylight();
}

void SkyAnalyzer::runTimes(const std::vector<SkyTime>& times) const
{
    tellUt1(times);
    _writeTimes(times);
}

std::vector<SunReport> SkyAnalyzer::positions(const std::vector<SunRequest>& requests) const
{
    if (requests.empty()) throw DataException("SkyAnalyzer: no positions.");
    const auto [first, last] = std::minmax_element(requests.begin(), requests.end(),
        [](const SunRequest& a, const SunRequest& b) { return b.time.secondsSince(a.time) > 0.0; });
    const SunEphemeris sun(first->time, last->time);
    const Atmosphere   air = airOf(m_cfg.sky.atmosphere);

    std::vector<SunReport> out;
    out.reserve(requests.size());
    for (const SunRequest& q : requests) {
        SunReport r;
        r.coordinates   = sun.coordinates(q.time);
        r.sky           = sun.inSky(q.time, q.site);
        r.seenElevation = apparentElevation(r.sky.elevation, air, q.site.latitude, q.site.height);
        const SunInSky before = sun.inSky(q.time.plusSeconds(-RATE_STEP), q.site);
        const SunInSky after  = sun.inSky(q.time.plusSeconds(RATE_STEP), q.site);
        r.azimuthRate   = std::remainder(after.azimuth - before.azimuth, TWO_PI) / (2.0 * RATE_STEP);
        r.elevationRate = (after.elevation - before.elevation) / (2.0 * RATE_STEP);
        out.push_back(r);
    }
    return out;
}

std::vector<SunReport> SkyAnalyzer::runSun(const std::vector<SunRequest>& requests) const
{
    std::vector<SunReport> r = positions(requests);
    std::vector<SkyTime>   times;
    for (const SunRequest& q : requests) times.push_back(q.time);
    tellUt1(times);
    _writeSun(requests, r);
    return r;
}

DaylightResult SkyAnalyzer::daylight() const
{
    constexpr std::size_t       MAX_DAYS = 3700;        // ten years
    constexpr double            TO_RAD   = std::numbers::pi / 180.0;
    const SkyDaylightConfig&    c     = m_cfg.sky.daylight;
    const CalendarTime          first = parseCalendar(c.start, "sky.daylight.start");
    const CalendarTime          last  = parseCalendar(c.end, "sky.daylight.end");
    const std::optional<double> ut1   = ownUt1(m_cfg.sky);
    const SkySite               site  = siteOf(m_cfg.sky.site);
    // The constructor of SkyTime checks that both dates exist.
    const double span = m_zone.toTime(last).secondsSince(m_zone.toTime(first)) / DAY;
    if (span > static_cast<double>(MAX_DAYS)) throw DataException("The daylight can be computed for at most 10 years.");

    DaylightResult r;
    r.days = sunDays(first, last, site, m_zone, c.horizonDeg * TO_RAD, ut1);
    const SkyTime begin = m_zone.toTime({first.year, first.month, first.day, 0, 0, 0.0}, ut1);
    const SkyTime end   = m_zone.toTime({last.year, last.month, last.day, 0, 0, 0.0}, ut1).plusSeconds(DAY);
    for (int year = first.year; year <= last.year; ++year) {
        for (const SkyTime& t : seasons(year)) {
            if (t.secondsSince(begin) >= 0.0 && end.secondsSince(t) > 0.0) r.seasons.push_back(t);
        }
    }
    r.paths = sunPaths(first.year, site, m_zone, airOf(m_cfg.sky.atmosphere), ut1);
    return r;
}

DaylightResult SkyAnalyzer::runDaylight() const
{
    DaylightResult r = daylight();
    LOKI_INFO("SkyAnalyzer: " + std::to_string(r.days.size()) + " days");
    _writeDaylight(r);
    return r;
}

TargetAzimuth SkyAnalyzer::runAzimuth(const std::vector<SunSight>& sights) const
{
    tellUt1(timesOf(sights));
    TargetAzimuth r = targetAzimuth(sights, siteOf(m_cfg.sky.site), accuracyOf(m_cfg.sky.sights),
                                    m_cfg.sky.sights.significance);
    tellAdjustment(r.adjustment);
    _writeAzimuth(sights, r);
    return r;
}

SunFix SkyAnalyzer::runPosition(const std::vector<SunSight>& sights) const
{
    tellUt1(timesOf(sights));
    SunFix r = sunFix(sights, airOf(m_cfg.sky.atmosphere), siteOf(m_cfg.sky.site), accuracyOf(m_cfg.sky.sights),
                      m_cfg.sky.sights.significance);
    tellAdjustment(r.adjustment);
    _writePosition(sights, r);
    return r;
}

std::string SkyAnalyzer::_dataset(const std::string& file) const
{
    if (!file.empty()) return std::filesystem::path(file).stem().string();
    std::string name = m_cfg.sky.site.name;
    for (char& ch : name) {
        if (!std::isalnum(static_cast<unsigned char>(ch)) && ch != '-') ch = '_';
    }
    return name;
}

} // namespace loki::geodesy
