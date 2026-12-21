#include <loki/core/duration.hpp>
#include <loki/core/exceptions.hpp>

#include <array>
#include <cctype>
#include <charconv>
#include <string>
#include <string_view>
#include <system_error>

using namespace loki;

namespace {

constexpr double SECONDS_PER_MS     = 1.0e-3;
constexpr double SECONDS_PER_MINUTE = 60.0;
constexpr double SECONDS_PER_HOUR   = 3600.0;
constexpr double SECONDS_PER_DAY    = 86400.0;
constexpr double DAYS_PER_YEAR      = 365.25;

struct DurationUnit {
    std::string_view name;
    double           seconds;
};

constexpr std::array<DurationUnit, 6> DURATION_UNITS{{
    {"ms",  SECONDS_PER_MS},
    {"s",   1.0},
    {"min", SECONDS_PER_MINUTE},
    {"h",   SECONDS_PER_HOUR},
    {"d",   SECONDS_PER_DAY},
    {"y",   DAYS_PER_YEAR * SECONDS_PER_DAY},
}};

std::string_view trim(std::string_view s)
{
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.remove_prefix(1);
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back())))  s.remove_suffix(1);
    return s;
}

} // anonymous namespace

namespace loki {

double parseDurationSeconds(const std::string& text)
{
    const std::string_view s = trim(text);
    if (s.empty()) {
        throw ConfigException("parseDurationSeconds: empty duration string.");
    }

    // Split into numeric part and unit suffix.
    std::size_t pos = 0;
    while (pos < s.size() &&
           (std::isdigit(static_cast<unsigned char>(s[pos])) || s[pos] == '.')) {
        ++pos;
    }
    const std::string_view numPart  = s.substr(0, pos);
    const std::string_view unitPart = trim(s.substr(pos));

    double value = 0.0;
    const auto [ptr, ec] = std::from_chars(numPart.data(),
                                           numPart.data() + numPart.size(), value);
    if (numPart.empty() || ec != std::errc{} || ptr != numPart.data() + numPart.size()) {
        throw ConfigException("parseDurationSeconds: invalid number in '" + text + "'.");
    }

    for (const auto& unit : DURATION_UNITS) {
        if (unitPart == unit.name) {
            return value * unit.seconds;
        }
    }

    throw ConfigException("parseDurationSeconds: unknown unit in '" + text +
                          "' (expected ms, s, min, h, d or y).");
}

} // namespace loki
