#pragma once

#include <loki/core/exceptions.hpp>
#include <loki/core/logger.hpp>
#include <loki/gnss/gnssTypes.hpp>

#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <string>
#include <vector>

/**
 * @file qcFormat.hpp
 * @brief Numbers and times in the output of loki_gnss_qc (internal).
 */
namespace loki::gnss::qcreport {

/// Number with a fixed count of decimals, "-" for NaN.
inline std::string fixed(double v, int decimals)
{
    if (!std::isfinite(v)) return "-";
    std::ostringstream o;
    o << std::fixed << std::setprecision(decimals) << v;
    return o.str();
}

/// Modified Julian date in GPS time, the same as the epochs in the RINEX file.
inline double mjdGps(const GpsTime& t)
{
    constexpr double GPS_EPOCH_MJD = 44244.0;
    return GPS_EPOCH_MJD + 7.0 * t.week + t.sow / 86400.0;
}

/// "2024-03-15 12:00:30" in GPS time.
inline std::string timeText(const GpsTime& t)
{
    using namespace std::chrono;
    const auto whole = static_cast<long long>(std::floor(t.sow + 0.5e-3));
    const auto day   = sys_days{year{1980} / January / 6} + days{7LL * t.week + whole / 86400};
    const year_month_day date{day};
    const long long      s = whole % 86400;
    const auto           two = [](long long v) { return (v < 10 ? "0" : "") + std::to_string(v); };
    std::string out = std::to_string(static_cast<int>(date.year())) + "-"
                    + two(static_cast<unsigned>(date.month())) + "-" + two(static_cast<unsigned>(date.day()))
                    + " " + two(s / 3600) + ":" + two(s / 60 % 60) + ":" + two(s % 60);
    const double rest = t.sow - static_cast<double>(whole);
    if (rest > 1.0e-3) out += fixed(rest, 3).substr(1);
    return out;
}

/// Width of the protocol.
inline constexpr std::size_t WIDTH = 110;

/// Tables of a text file with columns of a fixed width.
class TextReport {
public:
    TextReport(const std::filesystem::path& path, const std::string& title) : m_path(path)
    {
        std::filesystem::create_directories(path.parent_path());
        m_file.open(path);
        if (!m_file.is_open()) throw IoException("Cannot write " + path.string());
        m_file << std::left << std::string(WIDTH, '=') << "\n  " << title << "\n" << std::string(WIDTH, '=') << "\n";
    }
    void finish()
    {
        m_file << "\n" << std::string(WIDTH, '=') << "\n";
        m_file.close();
        if (m_file.fail()) throw IoException("Cannot write " + m_path.string());
        LOKI_INFO("Protocol written to " + m_path.string());
    }
    void section(const std::string& title)
    {
        m_file << "\n  " << title << "\n  " << std::string(WIDTH - 2, '-') << "\n";
    }
    void fact(const std::string& name, const std::string& value)
    {
        m_file << "  " << std::setw(22) << name << " : " << value << "\n";
    }
    void line(const std::string& text) { m_file << "  " << text << "\n"; }
    void row(const std::vector<int>& widths, const std::vector<std::string>& cells)
    {
        m_file << "  ";
        for (std::size_t i = 0; i < cells.size(); ++i)
            m_file << std::setw(i + 1 < cells.size() ? widths[i] : 0) << cells[i] << (i + 1 < cells.size() ? " " : "");
        m_file << "\n";
    }

private:
    std::filesystem::path m_path;
    std::ofstream         m_file;
};

/// Column of a table from a list.
template <typename List, typename Value>
std::vector<double> numbers(const List& list, const Value& value)
{
    std::vector<double> out;
    out.reserve(list.size());
    for (const auto& x : list) out.push_back(value(x));
    return out;
}

/// Column of texts from a list.
template <typename List, typename Value>
std::vector<std::string> texts(const List& list, const Value& value)
{
    std::vector<std::string> out;
    out.reserve(list.size());
    for (const auto& x : list) out.push_back(value(x));
    return out;
}

} // namespace loki::gnss::qcreport
