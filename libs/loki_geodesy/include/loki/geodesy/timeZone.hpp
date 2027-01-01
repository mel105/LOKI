#pragma once

#include <loki/geodesy/skyTime.hpp>

#include <optional>
#include <string>

namespace loki::geodesy {

/**
 * @brief Time zone of a clock: a fixed difference from UTC, or a European zone with summer time.
 *
 * Summer time of the European zones lasts from the last Sunday of March to the last Sunday of
 * October (of September until 1995), both at 1:00 UTC. It is used from 1981; the years before
 * have only the standard time here.
 */
class TimeZone {
public:

    /**
     * @brief Zone from its name.
     * @param name "UTC"; "WET", "CET", "EET" with European summer time; or "+05:30", "-3".
     * @throws ConfigException for another text.
     */
    explicit TimeZone(const std::string& name);

    [[nodiscard]] const std::string& name() const { return m_name; }

    /// @brief Difference of the clock from UTC [s] at an instant.
    [[nodiscard]] double offset(const SkyTime& time) const;

    /// @brief Difference without summer time [s].
    [[nodiscard]] double standardOffset() const { return m_standard; }

    /**
     * @brief Instant from the local date and time.
     *
     * The hour that comes twice in October is taken as the first one, in summer time.
     *
     * @throws DataException for a date or time that does not exist.
     */
    [[nodiscard]] SkyTime toTime(const CalendarTime& local, std::optional<double> ut1MinusUtc = {}) const;

    /// @brief Local date and time.
    [[nodiscard]] CalendarTime calendar(const SkyTime& time, int decimals = 9) const;

    /// @brief "2027-06-30 14:25:07" of the local clock.
    [[nodiscard]] std::string text(const SkyTime& time, int decimals = 0) const;

private:
    std::string m_name;
    double      m_standard{0.0};
    bool        m_summer{false};
};

} // namespace loki::geodesy
