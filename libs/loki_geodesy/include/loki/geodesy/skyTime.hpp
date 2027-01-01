#pragma once

#include <optional>
#include <string>

namespace loki::geodesy {

/// @brief Time scales of SkyTime.
enum class TimeScale {
    UTC,    ///< Civil time without the time zone, with leap seconds.
    UT1,    ///< Rotation of the Earth.
    TAI,    ///< Atomic time.
    TT,     ///< Terrestrial time of ephemerides, TAI + 32.184 s.
    GPS     ///< Time of the GPS system, TAI - 19 s.
};

/// @brief Parses "utc", "ut1", "tai", "tt", "gps".
/// @throws ConfigException for another text.
[[nodiscard]] TimeScale timeScaleFromString(const std::string& text);

/// @brief Julian date in two parts, so that it keeps microseconds.
struct JulianDate {
    double day{0.0};        ///< Midnight, ends with .5.
    double fraction{0.0};   ///< Part of the day, in [0, 1).

    [[nodiscard]] double total() const { return day + fraction; }
};

/// @brief Date and time of a clock.
struct CalendarTime {
    int    year{2000};
    int    month{1};
    int    day{1};
    int    hour{0};
    int    minute{0};
    double second{0.0};
};

/// @brief Axis of the rotation on the surface of the Earth, from the pole of the coordinates.
struct PolePosition {
    double x{0.0};      ///< To the meridian of Greenwich [rad].
    double y{0.0};      ///< To 90 degrees west [rad].
};

/**
 * @brief Instant of time known in several time scales, from 1972 to 2100.
 *
 * Leap seconds are those of the ERFA library. UT1 comes from a table of the IERS, or from a
 * value of UT1 - UTC given by the user. After the end of the table the last UT1 - UTC is kept.
 */
class SkyTime {
public:

    /// @brief 2000-01-01 12:00:00 TT.
    SkyTime();

    /**
     * @brief Instant from a date and time.
     * @param ut1MinusUtc Own value [s] used instead of the table.
     * @throws DataException for a date that does not exist, or outside the years 1972 - 2100.
     */
    SkyTime(const CalendarTime& time, TimeScale scale, std::optional<double> ut1MinusUtc = {});

    /// @brief Instant from a Julian date.
    static SkyTime fromJulianDate(const JulianDate& date, TimeScale scale,
                                  std::optional<double> ut1MinusUtc = {});

    /// @brief Instant from the GPS week (counted from 1980-01-06, no rollover) and its seconds.
    static SkyTime fromGpsWeek(int week, double secondOfWeek, std::optional<double> ut1MinusUtc = {});

    /// @brief Later instant, seconds are those of an atomic clock.
    [[nodiscard]] SkyTime plusSeconds(double seconds) const;

    /// @brief Time from an earlier instant [s].
    [[nodiscard]] double secondsSince(const SkyTime& earlier) const;

    /// @brief Julian date. A day of UTC with a leap second is 86401 s long, as in ERFA.
    [[nodiscard]] JulianDate julianDate(TimeScale scale) const;

    /// @brief Date and time, the second is rounded to the given count of decimals (0 - 9).
    [[nodiscard]] CalendarTime calendar(TimeScale scale, int decimals = 9) const;

    /// @brief "2027-01-01 12:00:00.000".
    [[nodiscard]] std::string text(TimeScale scale, int decimals = 3) const;

    /// @brief UT1 - UTC [s].
    [[nodiscard]] double ut1MinusUtc() const;

    /// @brief TAI - UTC, count of leap seconds [s].
    [[nodiscard]] double taiMinusUtc() const;

    /// @brief False after the end of the table of UT1, where UT1 is only an estimate.
    [[nodiscard]] bool ut1Known() const;

    /// @brief Position of the pole from the table of the IERS, after its end the last one.
    [[nodiscard]] PolePosition pole() const;

    /// @brief Weeks from 1980-01-06, no rollover; negative before.
    [[nodiscard]] int gpsWeek() const;

    /// @brief Seconds of the GPS week.
    [[nodiscard]] double gpsSecondOfWeek() const;

    /// @brief Day of the year in UTC, 1 = January 1.
    [[nodiscard]] int dayOfYear() const;

    /// @brief Greenwich mean sidereal time [rad], IAU 2006.
    [[nodiscard]] double meanSiderealTime() const;

    /// @brief Greenwich apparent sidereal time [rad], IAU 2006 with the nutation 2000A.
    [[nodiscard]] double apparentSiderealTime() const;

private:
    JulianDate            m_tai;
    std::optional<double> m_ut1Utc;     ///< Own value instead of the table.

    void _checkRange() const;
};

/// @brief "12:34:56.789" of an angle [rad] as hours of a clock.
[[nodiscard]] std::string hourText(double angle, int decimals);

} // namespace loki::geodesy
