#pragma once

#include <loki/geodesy/skyConfig.hpp>
#include <loki/geodesy/sunPosition.hpp>
#include <loki/geodesy/sunSights.hpp>
#include <loki/geodesy/timeZone.hpp>

#include <optional>
#include <string>
#include <vector>

namespace loki::geodesy {

/// @brief Place and time where the position of the Sun is wanted.
struct SunRequest {
    std::string name;
    SkySite     site;
    SkyTime     time;
};

/**
 * @brief Date and time from "2027-06-30 14:25:07.5", "2027-06-30T14:25" or "2027-06-30".
 * @throws ParseException, the message begins with where.
 */
[[nodiscard]] CalendarTime parseCalendar(const std::string& text, const std::string& where);

/// @brief Own UT1 - UTC of the config, empty = the table.
[[nodiscard]] std::optional<double> ownUt1(const SkyConfig& cfg);

/// @brief Place of the config.
[[nodiscard]] SkySite siteOf(const SkySiteConfig& cfg);

/**
 * @brief Reads the times of the task "time".
 * @throws FileNotFoundException, ParseException; DataException for no time.
 */
[[nodiscard]] std::vector<SkyTime> loadTimes(const SkyAppConfig& cfg);

/**
 * @brief Places and times of the task "sun", from the file or from the interval in the config.
 *
 * File, one position in a line: name; latitude; longitude [deg]; height [m]; local date and time.
 *
 * @throws FileNotFoundException, ParseException; DataException for no position, or more than 100000.
 */
[[nodiscard]] std::vector<SunRequest> loadSunRequests(const SkyAppConfig& cfg);

/**
 * @brief Angle from a text [rad].
 * @param unit  "gon", "deg", or "dms": degrees, minutes and seconds divided by spaces, - or :.
 * @param where Place of the text for the message of the exception.
 * @throws ParseException for another text.
 */
[[nodiscard]] double parseAngle(const std::string& text, const std::string& unit, const std::string& where);

/**
 * @brief Measurements of the Sun from sky.sights.file.
 *
 * Task "azimuth", one sight in a line: local time; face 1 or 2; edge of the Sun (left, right or
 * centre); horizontal reading to the Sun; horizontal reading to the target.
 * Task "position": local time; face; edge (lower, upper or centre); vertical reading.
 *
 * @throws ParseException for a wrong line, DataException for an empty file.
 */
[[nodiscard]] std::vector<SunSight> loadSights(const SkyAppConfig& cfg);

} // namespace loki::geodesy
