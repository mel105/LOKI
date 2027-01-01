#pragma once

#include <loki/geodesy/sunPosition.hpp>
#include <loki/geodesy/timeZone.hpp>

#include <array>
#include <optional>
#include <string>
#include <vector>

namespace loki::geodesy {

/// @brief Time when the Sun goes through an elevation in the morning and in the evening.
struct SunCrossing {
    std::optional<SkyTime> morning;     ///< Empty if the Sun does not reach the elevation.
    std::optional<SkyTime> evening;
};

/// @brief The Sun during one day at one place.
struct SunDay {
    CalendarTime date;                  ///< Local date, hours are zero.
    SkyTime      noon;                  ///< Highest Sun: passage through the meridian.
    double       noonElevation{0.0};    ///< Without refraction [rad].
    double       declination{0.0};      ///< At noon [rad].
    double       equationOfTime{0.0};   ///< At noon [s].
    SunCrossing  sun;                   ///< Sunrise and sunset, upper edge of the Sun.
    SunCrossing  civil;                 ///< Centre of the Sun 6 degrees under the horizon.
    SunCrossing  nautical;              ///< 12 degrees.
    SunCrossing  astronomical;          ///< 18 degrees.
    double       riseAzimuth{0.0};      ///< [rad], NaN without a sunrise.
    double       setAzimuth{0.0};
    double       length{0.0};           ///< From sunrise to sunset [s]; 0 or 86400 in the polar regions.
};

/**
 * @brief Computes days from one date to another one.
 *
 * Sunrise and sunset are those of almanacs: the upper edge of the Sun touches the horizon, the
 * air lifts it by 34 arcmin.
 *
 * @param horizon Elevation of the real horizon, for example of hills [rad].
 * @throws DataException if the last date is before the first one.
 */
[[nodiscard]] std::vector<SunDay> sunDays(const CalendarTime& first, const CalendarTime& last,
                                          const SkySite& site, const TimeZone& zone, double horizon,
                                          std::optional<double> ut1MinusUtc = {});

} // namespace loki::geodesy
