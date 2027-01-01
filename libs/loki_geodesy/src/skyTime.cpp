#include <loki/geodesy/skyTime.hpp>

#include "ut1Table.hpp"

#include <loki/core/exceptions.hpp>

#include <erfa.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <numbers>

using namespace loki;

namespace loki::geodesy {

namespace {

constexpr double DAY         = 86400.0;
constexpr double WEEK        = 7.0 * DAY;
constexpr double MJD_ZERO    = 2400000.5;
constexpr double TT_TAI      = 32.184;
constexpr double TAI_GPS     = 19.0;
constexpr double GPS_START   = 2444244.5;       // 1980-01-06
constexpr double FIRST_DAY   = 2441317.5;       // 1972-01-01, the first leap second system
constexpr double LAST_DAY    = 2488434.5;       // 2100-12-31
constexpr double TABLE_UNIT  = 1.0e-4;
constexpr double TWO_PI      = 2.0 * std::numbers::pi;

/// The fraction in [0, 1), the day ends with .5.
JulianDate normalized(double a, double b)
{
    const double whole = std::floor(a - 0.5) + 0.5;
    double       part  = (a - whole) + b;
    const double shift = std::floor(part);
    part -= shift;
    return part < 1.0 ? JulianDate{whole + shift, part} : JulianDate{whole + shift + 1.0, 0.0};
}

JulianDate shifted(const JulianDate& d, double seconds)
{
    return normalized(d.day, d.fraction + seconds / DAY);
}

double leapSeconds(const JulianDate& tai)
{
    double a = 0.0, b = 0.0;
    eraTaiutc(tai.day, tai.fraction, &a, &b);
    int    y = 0, m = 0, d = 0;
    double part = 0.0, leap = 0.0;
    eraJd2cal(a, b, &y, &m, &d, &part);
    eraDat(y, m, d, 0.0, &leap);
    return leap;
}

/// Value of a table of the rotation of the Earth, known is false after its end.
template <std::size_t N>
double tableValue(const std::array<int, N>& table, const JulianDate& tai, bool& known)
{
    const double at   = (tai.day - MJD_ZERO - UT1_TABLE_START + tai.fraction) / UT1_TABLE_STEP;
    known             = at <= static_cast<double>(N - 1);
    if (at <= 0.0) return table.front();
    if (!known) return table.back();
    const auto   i = std::min(static_cast<std::size_t>(at), N - 2);
    const double f = at - static_cast<double>(i);
    return (1.0 - f) * table[i] + f * table[i + 1];
}

/// UT1 - TAI [s] of the table.
double tableUt1(const JulianDate& tai, bool& known) { return TABLE_UNIT * tableValue(UT1_MINUS_TAI, tai, known); }

const char* erfaName(TimeScale scale) { return scale == TimeScale::UTC ? "UTC" : "TAI"; }

} // namespace

TimeScale timeScaleFromString(const std::string& text)
{
    if (text == "utc") return TimeScale::UTC;
    if (text == "ut1") return TimeScale::UT1;
    if (text == "tai") return TimeScale::TAI;
    if (text == "tt") return TimeScale::TT;
    if (text == "gps") return TimeScale::GPS;
    throw ConfigException("Unknown time scale '" + text + "'. Use utc, ut1, tai, tt or gps.");
}

SkyTime::SkyTime() : m_tai(shifted({2451544.5, 0.5}, -TT_TAI)) {}

SkyTime::SkyTime(const CalendarTime& t, TimeScale scale, std::optional<double> ut1MinusUtc)
{
    double    a = 0.0, b = 0.0;
    const int status = eraDtf2d(erfaName(scale), t.year, t.month, t.day, t.hour, t.minute, t.second, &a, &b);
    // 2 and 3: the second is after the end of the day; ERFA knows the days with a leap second.
    if (status < 0 || status >= 2 || !std::isfinite(t.second)) {
        throw DataException("The date or time does not exist: year " + std::to_string(t.year) + ", month "
                            + std::to_string(t.month) + ", day " + std::to_string(t.day) + ", "
                            + std::to_string(t.hour) + ":" + std::to_string(t.minute) + ":"
                            + std::to_string(t.second) + ".");
    }
    // The fraction of a UTC day with a leap second must stay as it is.
    *this = fromJulianDate({a, b}, scale, ut1MinusUtc);
}

SkyTime SkyTime::fromJulianDate(const JulianDate& date, TimeScale scale, std::optional<double> ut1MinusUtc)
{
    SkyTime    out;
    const auto d = scale == TimeScale::UTC ? date : normalized(date.day, date.fraction);
    if (!(date.total() >= FIRST_DAY && date.total() < LAST_DAY + 1.0)) {
        throw DataException("The time is outside the years 1972 - 2100.");
    }
    out.m_ut1Utc = ut1MinusUtc;
    switch (scale) {
    case TimeScale::UTC: {
        double a = 0.0, b = 0.0;
        eraUtctai(d.day, d.fraction, &a, &b);
        out.m_tai = normalized(a, b);
        break;
    }
    case TimeScale::UT1: {
        // UT1 - TAI changes by less than 4 ms a day, so the second step is exact.
        out.m_tai = d;
        for (int i = 0; i < 3; ++i) {
            bool         known  = true;
            const double offset = ut1MinusUtc ? *ut1MinusUtc - leapSeconds(out.m_tai) : tableUt1(out.m_tai, known);
            out.m_tai           = shifted(d, -offset);
        }
        break;
    }
    case TimeScale::TAI: out.m_tai = d; break;
    case TimeScale::TT: out.m_tai = shifted(d, -TT_TAI); break;
    case TimeScale::GPS: out.m_tai = shifted(d, TAI_GPS); break;
    }
    out._checkRange();
    return out;
}

SkyTime SkyTime::fromGpsWeek(int week, double secondOfWeek, std::optional<double> ut1MinusUtc)
{
    if (!(secondOfWeek >= 0.0 && secondOfWeek < WEEK)) {
        throw DataException("The second of the GPS week must be in [0, 604800).");
    }
    return fromJulianDate({GPS_START + 7.0 * week, secondOfWeek / DAY}, TimeScale::GPS, ut1MinusUtc);
}

void SkyTime::_checkRange() const
{
    if (!(m_tai.total() >= FIRST_DAY && m_tai.total() < LAST_DAY + 2.0)) {
        throw DataException("The time is outside the years 1972 - 2100.");
    }
}

SkyTime SkyTime::plusSeconds(double seconds) const
{
    SkyTime out = *this;
    out.m_tai   = shifted(m_tai, seconds);
    out._checkRange();
    return out;
}

double SkyTime::secondsSince(const SkyTime& earlier) const
{
    return DAY * ((m_tai.day - earlier.m_tai.day) + (m_tai.fraction - earlier.m_tai.fraction));
}

JulianDate SkyTime::julianDate(TimeScale scale) const
{
    switch (scale) {
    case TimeScale::UTC: {
        double a = 0.0, b = 0.0;
        eraTaiutc(m_tai.day, m_tai.fraction, &a, &b);
        return normalized(a, b);
    }
    case TimeScale::UT1: return shifted(m_tai, ut1MinusUtc() - taiMinusUtc());
    case TimeScale::TT: return shifted(m_tai, TT_TAI);
    case TimeScale::GPS: return shifted(m_tai, -TAI_GPS);
    case TimeScale::TAI: break;
    }
    return m_tai;
}

CalendarTime SkyTime::calendar(TimeScale scale, int decimals) const
{
    const JulianDate d = julianDate(scale);
    CalendarTime     t;
    int              clock[4]{};
    decimals = std::clamp(decimals, 0, 9);
    eraD2dtf(erfaName(scale), decimals, d.day, d.fraction, &t.year, &t.month, &t.day, clock);
    t.hour   = clock[0];
    t.minute = clock[1];
    t.second = clock[2] + clock[3] * std::pow(10.0, -decimals);
    return t;
}

std::string SkyTime::text(TimeScale scale, int decimals) const
{
    const CalendarTime t = calendar(scale, decimals);
    char               buffer[64];
    std::snprintf(buffer, sizeof buffer, "%04d-%02d-%02d %02d:%02d:%0*.*f", t.year, t.month, t.day,
                  t.hour, t.minute, decimals > 0 ? decimals + 3 : 2, decimals, t.second);
    return buffer;
}

double SkyTime::ut1MinusUtc() const
{
    bool known = true;
    return m_ut1Utc ? *m_ut1Utc : tableUt1(m_tai, known) + taiMinusUtc();
}

double SkyTime::taiMinusUtc() const { return leapSeconds(m_tai); }

bool SkyTime::ut1Known() const
{
    bool known = true;
    tableUt1(m_tai, known);
    return known || m_ut1Utc.has_value();
}

PolePosition SkyTime::pole() const
{
    constexpr double UNIT  = 1.0e-3 * std::numbers::pi / (180.0 * 3600.0);
    bool             known = true;
    return {UNIT * tableValue(POLE_X, m_tai, known), UNIT * tableValue(POLE_Y, m_tai, known)};
}

int SkyTime::gpsWeek() const
{
    const JulianDate d = julianDate(TimeScale::GPS);
    return static_cast<int>(std::floor((d.day - GPS_START) / 7.0));
}

double SkyTime::gpsSecondOfWeek() const
{
    const JulianDate d = julianDate(TimeScale::GPS);
    return DAY * ((d.day - GPS_START - 7.0 * gpsWeek()) + d.fraction);
}

int SkyTime::dayOfYear() const
{
    const JulianDate   d = julianDate(TimeScale::UTC);
    const CalendarTime t = calendar(TimeScale::UTC);
    double             zero = 0.0, day = 0.0;
    eraCal2jd(t.year, 1, 1, &zero, &day);
    return static_cast<int>(std::lround(d.day - zero - day)) + 1;
}

double SkyTime::meanSiderealTime() const
{
    const JulianDate ut = julianDate(TimeScale::UT1), tt = julianDate(TimeScale::TT);
    return eraGmst06(ut.day, ut.fraction, tt.day, tt.fraction);
}

double SkyTime::apparentSiderealTime() const
{
    const JulianDate ut = julianDate(TimeScale::UT1), tt = julianDate(TimeScale::TT);
    return eraGst06a(ut.day, ut.fraction, tt.day, tt.fraction);
}

std::string hourText(double angle, int decimals)
{
    decimals           = std::clamp(decimals, 0, 9);
    const double unit  = std::pow(10.0, decimals);
    const double whole = std::fmod(angle, TWO_PI) / TWO_PI;
    auto         ticks = static_cast<long long>(std::llround((whole < 0.0 ? whole + 1.0 : whole) * DAY * unit));
    const auto   scale = static_cast<long long>(unit);
    ticks %= static_cast<long long>(DAY) * scale;
    const long long seconds = ticks / scale;
    char            buffer[64];
    int             size = std::snprintf(buffer, sizeof buffer, "%02lld:%02lld:%02lld", seconds / 3600,
                                         seconds / 60 % 60, seconds % 60);
    if (decimals > 0) {
        std::snprintf(buffer + size, sizeof buffer - static_cast<std::size_t>(size), ".%0*lld", decimals,
                      ticks % scale);
    }
    return buffer;
}

} // namespace loki::geodesy
