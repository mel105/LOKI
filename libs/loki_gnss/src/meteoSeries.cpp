#include <loki/gnss/meteoSeries.hpp>

#include "csvRows.hpp"

#include <loki/core/exceptions.hpp>

#include <algorithm>
#include <cmath>
#include <utility>

using namespace loki;

namespace loki::gnss {

namespace {

constexpr double ZERO_C_K = 273.15;

} // namespace

MeteoSeries::MeteoSeries(const std::filesystem::path& csv)
{
    csvrows::CsvRows in(csv);
    const auto time = in.column({"time"}), mjd = in.column({"mjd"}), pressure = in.column({"pressure_hpa"}),
               temperature = in.column({"temperature_c"}), mean = in.column({"mean_temperature_k"});
    if ((time < 0 && mjd < 0) || pressure < 0)
        throw ParseException("The file with pressure needs the columns time (or mjd) and pressure_hpa: " + csv.string());

    while (in.next()) {
        MeteoEpoch e;
        if (time >= 0) {
            e.time = in.time(time);
        } else {
            const double v = in.number(mjd);
            if (!std::isfinite(v)) throw ParseException("No time" + in.where());
            e.time = GpsTime::fromTimeStamp(::TimeStamp::fromMjd(v));
        }
        e.pressureHpa  = in.number(pressure);
        e.temperatureK = in.number(temperature) + ZERO_C_K;
        e.meanTempK    = in.number(mean);
        if (!std::isfinite(e.pressureHpa)) continue;
        constexpr double P_MIN = 300.0, P_MAX = 1100.0, T_MIN = 180.0, T_MAX = 340.0;
        if (e.pressureHpa < P_MIN || e.pressureHpa > P_MAX)
            throw DataException("Pressure must be 300 to 1100 hPa" + in.where());
        if (e.temperatureK < T_MIN || e.temperatureK > T_MAX)
            throw DataException("Temperature must be -93 to 67 deg C" + in.where());
        if (e.meanTempK < T_MIN || e.meanTempK > T_MAX)
            throw DataException("Mean temperature must be 180 to 340 K" + in.where());
        m_epochs.push_back(e);
    }
    if (m_epochs.empty()) throw DataException("No pressure in " + csv.string());
    _sort();
}

MeteoSeries::MeteoSeries(std::vector<MeteoEpoch> epochs) : m_epochs(std::move(epochs))
{
    if (m_epochs.empty()) throw DataException("No pressure.");
    _sort();
}

void MeteoSeries::_sort()
{
    std::sort(m_epochs.begin(), m_epochs.end(), [](const auto& a, const auto& b) {
        return a.time.totalSeconds() < b.time.totalSeconds();
    });
}

MeteoEpoch MeteoSeries::at(const GpsTime& time) const
{
    constexpr double SAME_S = 0.5;
    const double     t      = time.totalSeconds();
    MeteoEpoch       out;
    out.time = time;
    const auto after = std::lower_bound(m_epochs.begin(), m_epochs.end(), t - SAME_S, [](const MeteoEpoch& e, double v) {
        return e.time.totalSeconds() < v;
    });
    if (after == m_epochs.end()) return out;
    if (std::abs(after->time.totalSeconds() - t) <= SAME_S) {
        out = *after;
        out.time = time;
        return out;
    }
    if (after == m_epochs.begin()) return out;
    const MeteoEpoch &a = *(after - 1), &b = *after;
    const double      span = b.time.totalSeconds() - a.time.totalSeconds();
    if (span > MAX_GAP_S + SAME_S) return out;
    const double w       = (t - a.time.totalSeconds()) / span;
    const auto   between = [w](double x, double y) { return x + w * (y - x); };
    out.pressureHpa  = between(a.pressureHpa, b.pressureHpa);
    out.temperatureK = between(a.temperatureK, b.temperatureK);
    out.meanTempK    = between(a.meanTempK, b.meanTempK);
    return out;
}

double pressureAtHeight(double pressureHpa, double temperatureK, double riseM)
{
    // Barometric formula with the lapse rate of the standard atmosphere.
    constexpr double LAPSE_K_M = 0.0065, GRAVITY = 9.80665, GAS_DRY_AIR = 287.05;
    return pressureHpa * std::pow(1.0 - LAPSE_K_M * riseM / temperatureK, GRAVITY / (GAS_DRY_AIR * LAPSE_K_M));
}

} // namespace loki::gnss
