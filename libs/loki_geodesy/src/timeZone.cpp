#include <loki/geodesy/timeZone.hpp>

#include <loki/core/exceptions.hpp>

#include <chrono>
#include <cmath>
#include <cstdio>
#include <regex>

using namespace loki;

namespace loki::geodesy {

namespace {

constexpr double HOUR = 3600.0, DAY = 86400.0;
constexpr double UNIX_START     = 2440587.5;    // 1970-01-01
constexpr double MAX_OFFSET     = 14.0;         // hours
constexpr int    FIRST_SUMMER   = 1981;
constexpr int    LAST_SEPTEMBER = 1995;

/// Julian date of 1:00 UTC of the last Sunday of a month.
double lastSunday(int year, std::chrono::month month)
{
    const std::chrono::sys_days day{std::chrono::year(year) / month / std::chrono::Sunday[std::chrono::last]};
    return UNIX_START + static_cast<double>(day.time_since_epoch().count()) + HOUR / DAY;
}

/// Date and time moved by whole minutes. The second stays, so 23:59:60 UTC is 0:59:60 in CET.
CalendarTime movedBy(CalendarTime t, double seconds)
{
    using namespace std::chrono;
    const year_month_day date{year(t.year), month(static_cast<unsigned>(t.month)),
                              std::chrono::day(static_cast<unsigned>(t.day))};
    const auto           at    = sys_days(date) + hours(t.hour) + minutes(t.minute + std::lround(seconds / 60.0));
    const sys_days       whole = floor<days>(at);
    const year_month_day moved{whole};
    const auto           rest  = (at - whole).count();
    t.year   = static_cast<int>(moved.year());
    t.month  = static_cast<int>(static_cast<unsigned>(moved.month()));
    t.day    = static_cast<int>(static_cast<unsigned>(moved.day()));
    t.hour   = static_cast<int>(rest / 60);
    t.minute = static_cast<int>(rest % 60);
    return t;
}

} // namespace

TimeZone::TimeZone(const std::string& name) : m_name(name)
{
    if (name == "UTC") return;
    if (name == "WET" || name == "CET" || name == "EET") {
        m_standard = name == "WET" ? 0.0 : name == "CET" ? HOUR : 2.0 * HOUR;
        m_summer   = true;
        return;
    }
    static const std::regex OFFSET(R"(([+-])(\d{1,2})(?::([0-5]\d))?)");
    std::smatch             m;
    if (std::regex_match(name, m, OFFSET)) {
        const double hours = std::stod(m[2]) + (m[3].matched ? std::stod(m[3]) / 60.0 : 0.0);
        if (hours <= MAX_OFFSET) {
            m_standard = (m[1] == "-" ? -HOUR : HOUR) * hours;
            return;
        }
    }
    throw ConfigException("Unknown time zone '" + name + "'. Use UTC, WET, CET, EET or a difference like +05:30.");
}

double TimeZone::offset(const SkyTime& time) const
{
    if (!m_summer) return m_standard;
    const int year = time.calendar(TimeScale::UTC).year;
    if (year < FIRST_SUMMER) return m_standard;
    const double now = time.julianDate(TimeScale::UTC).total();
    const bool   summer = now >= lastSunday(year, std::chrono::March)
                        && now < lastSunday(year, year > LAST_SEPTEMBER ? std::chrono::October
                                                                        : std::chrono::September);
    return m_standard + (summer ? HOUR : 0.0);
}

SkyTime TimeZone::toTime(const CalendarTime& local, std::optional<double> ut1MinusUtc) const
{
    const SkyTime clock(local, TimeScale::UTC, ut1MinusUtc);    // checks the date too
    if (m_summer) {
        const SkyTime summer(movedBy(local, -m_standard - HOUR), TimeScale::UTC, ut1MinusUtc);
        if (offset(summer) > m_standard) return summer;
        const SkyTime winter(movedBy(local, -m_standard), TimeScale::UTC, ut1MinusUtc);
        if (offset(winter) > m_standard) {
            throw DataException("The local time " + clock.text(TimeScale::UTC, 0)
                                + " does not exist, the clock goes one hour forward then.");
        }
    }
    return m_standard == 0.0 ? clock
                             : SkyTime(movedBy(local, -m_standard), TimeScale::UTC, ut1MinusUtc);
}

CalendarTime TimeZone::calendar(const SkyTime& time, int decimals) const
{
    return movedBy(time.calendar(TimeScale::UTC, decimals), offset(time));
}

std::string TimeZone::text(const SkyTime& time, int decimals) const
{
    const CalendarTime t = calendar(time, decimals);
    char               buffer[64];
    std::snprintf(buffer, sizeof buffer, "%04d-%02d-%02d %02d:%02d:%0*.*f", t.year, t.month, t.day, t.hour,
                  t.minute, decimals > 0 ? decimals + 3 : 2, decimals, t.second);
    return buffer;
}

} // namespace loki::geodesy
