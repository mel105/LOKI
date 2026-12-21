#pragma once

#include <string>

namespace loki {

/**
 * @brief Parses a human-readable duration string into seconds.
 *
 * Format: a non-negative decimal number immediately followed by a unit,
 * surrounding whitespace allowed. Supported units:
 *   "ms"  milliseconds
 *   "s"   seconds
 *   "min" minutes
 *   "h"   hours
 *   "d"   days
 *   "y"   Julian years (365.25 days)
 *
 * Examples: "500ms", "10s", "15min", "6h", "365d", "1.5y".
 *
 * @param text Duration string.
 * @return Duration in seconds (>= 0).
 * @throws ConfigException if the string is empty, the number is missing or
 *         negative, or the unit is not recognised.
 */
[[nodiscard]]
double parseDurationSeconds(const std::string& text);

} // namespace loki
