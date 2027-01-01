#include <loki/geodesy/sunDay.hpp>

#include <loki/core/exceptions.hpp>

#include <chrono>
#include <cmath>
#include <functional>
#include <limits>
#include <numbers>

using namespace loki;

namespace loki::geodesy {

namespace {

constexpr double PI         = std::numbers::pi;
constexpr double TO_RAD     = PI / 180.0;
constexpr double DAY        = 86400.0;
constexpr double HALF_DAY   = 43200.0;
constexpr double HORIZONTAL = 34.0 / 60.0 * TO_RAD;     // refraction used by almanacs
constexpr double ACCURACY   = 1.0e-3;                   // s

std::chrono::sys_days dayOf(const CalendarTime& t)
{
    return std::chrono::sys_days(std::chrono::year(t.year) / t.month / t.day);
}

/// Time where f changes from minus to plus, empty if both ends have the same sign.
std::optional<SkyTime> root(const SkyTime& from, double a, double b, const std::function<double(const SkyTime&)>& f)
{
    const double atA = f(from.plusSeconds(a)), atB = f(from.plusSeconds(b));
    if ((atA < 0.0) == (atB < 0.0)) return std::nullopt;
    while (std::abs(b - a) > ACCURACY) {
        const double middle = 0.5 * (a + b);
        ((f(from.plusSeconds(middle)) < 0.0) == (atA < 0.0) ? a : b) = middle;
    }
    return from.plusSeconds(0.5 * (a + b));
}

} // namespace

std::vector<SunDay> sunDays(const CalendarTime& first, const CalendarTime& last, const SkySite& site,
                            const TimeZone& zone, double horizon, std::optional<double> ut1MinusUtc)
{
    const auto at = [&](std::chrono::sys_days day) {
        const std::chrono::year_month_day date{day};
        return CalendarTime{static_cast<int>(date.year()), static_cast<int>(static_cast<unsigned>(date.month())),
                            static_cast<int>(static_cast<unsigned>(date.day())), 12, 0, 0.0};
    };
    const std::chrono::sys_days begin = dayOf(first), end = dayOf(last);
    if (end < begin) throw DataException("The last day is before the first one.");

    const SunEphemeris sun(zone.toTime(at(begin), ut1MinusUtc), zone.toTime(at(end), ut1MinusUtc).plusSeconds(DAY));
    const Atmosphere   standard{1010.0, 10.0, 0.0};
    // The air over hills lifts less than at the horizon.
    const double lifted = HORIZONTAL * refraction(horizon, standard, site.latitude, site.height)
                        / refraction(0.0, standard, site.latitude, site.height);

    std::vector<SunDay> out;
    for (std::chrono::sys_days day = begin; day <= end; day += std::chrono::days(1)) {
        SunDay d;
        d.date = at(day);
        d.noon = zone.toTime(d.date, ut1MinusUtc);
        for (int i = 0; i < 5; ++i) {
            const double away = sun.inSky(d.noon, site).hourAngle / (2.0 * PI) * DAY;
            d.noon            = d.noon.plusSeconds(-away);
            if (std::abs(away) < ACCURACY) break;
        }
        d.date.hour = 0;
        const SunInSky       highest     = sun.inSky(d.noon, site);
        const SunCoordinates coordinates = sun.coordinates(d.noon);
        d.noonElevation  = highest.elevation;
        d.declination    = coordinates.declination;
        d.equationOfTime = coordinates.equationOfTime;

        const auto crossing = [&](double elevation) {
            const auto above = [&](const SkyTime& t) { return sun.inSky(t, site).elevation - elevation; };
            return SunCrossing{root(d.noon, -HALF_DAY, 0.0, above), root(d.noon, 0.0, HALF_DAY, above)};
        };
        const double edge = horizon - lifted - highest.semidiameter;
        d.sun             = crossing(edge);
        d.civil           = crossing(-6.0 * TO_RAD);
        d.nautical        = crossing(-12.0 * TO_RAD);
        d.astronomical    = crossing(-18.0 * TO_RAD);
        const auto azimuth = [&](const std::optional<SkyTime>& t) {
            return t ? sun.inSky(*t, site).azimuth : std::numeric_limits<double>::quiet_NaN();
        };
        d.riseAzimuth = azimuth(d.sun.morning);
        d.setAzimuth  = azimuth(d.sun.evening);
        if (d.sun.morning && d.sun.evening) {
            d.length = d.sun.evening->secondsSince(*d.sun.morning);
        } else if (d.sun.morning || d.sun.evening) {
            // The first or the last day of the polar summer.
            d.length = HALF_DAY + (d.sun.morning ? d.noon.secondsSince(*d.sun.morning)
                                                 : d.sun.evening->secondsSince(d.noon));
        } else {
            d.length = d.noonElevation > edge ? DAY : 0.0;
        }
        out.push_back(std::move(d));
    }
    return out;
}

} // namespace loki::geodesy
