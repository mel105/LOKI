#include <loki/gnss/gnssUtils.hpp>

#include <loki/core/exceptions.hpp>

#include <chrono>
#include <cmath>
#include <vector>

namespace loki::gnss {

// =============================================================================
//  chooseCode
// =============================================================================

ChosenCode chooseCode(const SatObs& sat, GnssSystem system)
{
    // Maximum physically plausible pseudorange [m].
    // GEO orbit radius ~42 164 km; 45 000 km provides a generous upper bound.
    constexpr double MAX_PR = 4.5e7;

    std::vector<std::string> priority;
    switch (system) {
        case GnssSystem::GPS:
        case GnssSystem::QZSS:
            priority = {"C1C", "C1W", "C2W", "C2C", "C1X", "C5X"};
            break;
        case GnssSystem::GALILEO:
            priority = {"C1C", "C1X", "C5X", "C7X", "C8X"};
            break;
        case GnssSystem::GLONASS:
            priority = {"C1C", "C1P", "C2C", "C2P"};
            break;
        case GnssSystem::BEIDOU:
            priority = {"C2I", "C6I", "C7I", "C1X", "C5X"};
            break;
        default:
            return {};
    }

    for (const auto& code : priority) {
        const auto it = sat.obs.find(code);
        if (it != sat.obs.end() && it->second.valid &&
            it->second.value > 1.0e6 && it->second.value < MAX_PR)
            return {it->second.value, code};
    }
    return {};
}

double selectPseudorange(const SatObs& sat, GnssSystem system)
{
    return chooseCode(sat, system).rangeM;
}

// =============================================================================
//  elevationWeight
// =============================================================================

double elevationWeight(double elevRad)
{
    const double s = std::sin(elevRad);
    return s * s;
}

// =============================================================================
//  isbKey
// =============================================================================

std::string isbKey(GnssSystem system)
{
    switch (system) {
        case GnssSystem::GLONASS: return "GLONASS";
        case GnssSystem::GALILEO: return "GALILEO";
        case GnssSystem::BEIDOU:  return "BEIDOU";
        default:                  return "";   // GPS / QZSS: reference clock
    }
}

// =============================================================================
//  Times
// =============================================================================

namespace {

constexpr double SECONDS_PER_WEEK = 604800.0;

} // namespace

GpsTime gpsTimeFromCalendar(int year, int month, int day, int hour, int minute, double second)
{
    using namespace std::chrono;
    const year_month_day date{std::chrono::year{year}, std::chrono::month(static_cast<unsigned>(month)),
                              std::chrono::day(static_cast<unsigned>(day))};
    if (!date.ok())
        throw ParseException("GNSS: the date " + std::to_string(year) + "-" + std::to_string(month)
                             + "-" + std::to_string(day) + " does not exist.");
    constexpr sys_days GPS_EPOCH{std::chrono::year{1980} / January / 6};
    const auto         days = (sys_days{date} - GPS_EPOCH).count();
    GpsTime            t;
    t.week = static_cast<int>(days / 7);
    t.sow  = static_cast<double>(days % 7) * 86400.0 + hour * 3600.0 + minute * 60.0;
    return shiftTime(t, second);
}

GpsTime shiftTime(const GpsTime& t, double seconds)
{
    GpsTime out = t;
    out.sow += seconds;
    while (out.sow < 0.0)               { out.sow += SECONDS_PER_WEEK; --out.week; }
    while (out.sow >= SECONDS_PER_WEEK) { out.sow -= SECONDS_PER_WEEK; ++out.week; }
    return out;
}

double gpsMinusUtc(const GpsTime& t)
{
    // mjd() of the UTC time stamp against the same instant counted in GPS time.
    constexpr double GPS_EPOCH_MJD = 44244.0;
    const double     gpsMjd        = GPS_EPOCH_MJD + t.week * 7.0 + t.sow / 86400.0;
    return std::round((gpsMjd - t.toTimeStamp().mjd()) * 86400.0);
}

} // namespace loki::gnss
