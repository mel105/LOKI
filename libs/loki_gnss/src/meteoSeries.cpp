#include <loki/gnss/meteoSeries.hpp>

#include <loki/core/exceptions.hpp>

#include <algorithm>
#include <cmath>
#include <fstream>
#include <string>

using namespace loki;

namespace loki::gnss {

namespace {

constexpr double ZERO_C_K = 273.15;

std::vector<std::string> split(const std::string& line, char separator)
{
    std::vector<std::string> out;
    std::string              cell;
    const auto               push = [&] {
        const auto a = cell.find_first_not_of(" \t\r\""), b = cell.find_last_not_of(" \t\r\"");
        out.push_back(a == std::string::npos ? "" : cell.substr(a, b - a + 1));
        cell.clear();
    };
    for (const char c : line) {
        if (c == separator) push();
        else cell += c;
    }
    push();
    return out;
}

} // namespace

MeteoSeries::MeteoSeries(const std::filesystem::path& csv)
{
    std::ifstream in(csv);
    if (!in.is_open()) throw IoException("Cannot open " + csv.string());
    std::string line;
    std::getline(in, line);
    if (line.rfind("\xEF\xBB\xBF", 0) == 0) line.erase(0, 3);       // byte order mark of Excel
    const char  separator = line.find(';') != std::string::npos ? ';' : ',';
    const auto  header    = split(line, separator);
    const auto  column    = [&](const char* name) {
        return std::find(header.begin(), header.end(), name) - header.begin();
    };
    const auto  n = static_cast<std::ptrdiff_t>(header.size());
    const auto  time = column("time"), mjd = column("mjd"), pressure = column("pressure_hpa"),
                temperature = column("temperature_c"), mean = column("mean_temperature_k");
    if ((time == n && mjd == n) || pressure == n)
        throw ParseException("The file with pressure needs the columns time (or mjd) and pressure_hpa: " + csv.string());

    for (int row = 2; std::getline(in, line); ++row) {
        if (line.find_first_not_of(" \t\r;,") == std::string::npos) continue;
        const auto  cells = split(line, separator);
        const auto  where = [&] { return ", row " + std::to_string(row) + " of " + csv.string(); };
        const auto  number = [&](std::ptrdiff_t c) {
            if (c == n || static_cast<std::size_t>(c) >= cells.size() || cells[static_cast<std::size_t>(c)].empty())
                return std::numeric_limits<double>::quiet_NaN();
            const std::string& cell = cells[static_cast<std::size_t>(c)];
            try {
                std::size_t  used = 0;
                const double v    = std::stod(cell, &used);
                if (used == cell.size()) return v;
            } catch (const std::exception&) {
                // Reported below together with a number followed by other characters.
            }
            throw ParseException("Not a number: '" + cell + "'" + where());
        };
        MeteoEpoch e;
        if (time != n) {
            std::string text = static_cast<std::size_t>(time) < cells.size() ? cells[static_cast<std::size_t>(time)] : "";
            std::replace(text.begin(), text.end(), 'T', ' ');
            if (!text.empty() && text.back() == 'Z') text.pop_back();
            constexpr std::size_t WITHOUT_SECONDS = 16;
            if (text.size() == WITHOUT_SECONDS) text += ":00";
            try {
                e.time = GpsTime::fromTimeStamp(::TimeStamp(text));
            } catch (const std::exception&) {
                throw ParseException("Wrong time '" + text + "', expected YYYY-MM-DD hh:mm" + where());
            }
        } else {
            const double v = number(mjd);
            if (!std::isfinite(v)) throw ParseException("No time" + where());
            e.time = GpsTime::fromTimeStamp(::TimeStamp::fromMjd(v));
        }
        e.pressureHpa  = number(pressure);
        e.temperatureK = number(temperature) + ZERO_C_K;
        e.meanTempK    = number(mean);
        if (!std::isfinite(e.pressureHpa)) continue;
        constexpr double P_MIN = 300.0, P_MAX = 1100.0, T_MIN = 180.0, T_MAX = 340.0;
        if (e.pressureHpa < P_MIN || e.pressureHpa > P_MAX)
            throw DataException("Pressure must be 300 to 1100 hPa" + where());
        if (e.temperatureK < T_MIN || e.temperatureK > T_MAX)
            throw DataException("Temperature must be -93 to 67 deg C" + where());
        if (e.meanTempK < T_MIN || e.meanTempK > T_MAX)
            throw DataException("Mean temperature must be 180 to 340 K" + where());
        m_epochs.push_back(e);
    }
    if (m_epochs.empty()) throw DataException("No pressure in " + csv.string());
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
