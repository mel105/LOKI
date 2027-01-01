#pragma once

#include <loki/geodesy/skyConfig.hpp>
#include <loki/geodesy/skyTime.hpp>

#include "reportFormat.hpp"

#include <loki/core/exceptions.hpp>
#include <loki/core/logger.hpp>

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <numbers>
#include <string>
#include <utility>
#include <vector>

/**
 * @file skyProtocol.hpp
 * @brief Protocols of loki_sky, loki_orbit and of tides: layout and lines common to their tasks (internal).
 */
namespace loki::geodesy::skyreport {

using geodesyreport::fixed;

inline constexpr double      TO_DEG    = 180.0 / std::numbers::pi;
inline constexpr double      TO_ARCSEC = 3600.0 * TO_DEG;
inline constexpr std::size_t WIDTH     = 130;

inline double mjdUtc(const SkyTime& t)
{
    constexpr double MJD_ZERO = 2400000.5;
    const JulianDate d = t.julianDate(TimeScale::UTC);
    return (d.day - MJD_ZERO) + d.fraction;
}

/// "ORBIT" from "orbit".
inline std::string upper(std::string text)
{
    std::transform(text.begin(), text.end(), text.begin(),
                   [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
    return text;
}

/// Protocol with the title and the line under the columns; program is for example "orbit".
class Protocol {
public:
    Protocol(const std::filesystem::path& dir, const std::string& program, const std::string& dataset,
             const std::string& title)
        : m_path(dir / (program + "_" + dataset + "_protocol.txt"))
    {
        std::filesystem::create_directories(dir);
        m_file.open(m_path);
        if (!m_file.is_open()) throw IoException("Cannot write " + m_path.string());
        m_file << std::left << m_rule << "\n  LOKI " << upper(program) << " PROTOCOL -- " << title << "\n" << m_rule << "\n";
    }
    ~Protocol()
    {
        m_file << "\n" << m_rule << "\n";
        LOKI_INFO("Protocol written to " + m_path.string());
    }
    Protocol(const Protocol&)            = delete;
    Protocol& operator=(const Protocol&) = delete;

    void fact(const std::string& name, const std::string& value)
    {
        m_file << "  " << std::setw(20) << name << " : " << value << "\n";
    }
    void line(const std::string& text = "") { m_file << text << "\n"; }

    /// Head of a table; the widths stay for the next rows.
    void head(const std::vector<std::pair<std::string, int>>& columns)
    {
        m_widths.clear();
        std::vector<std::string> names;
        for (const auto& [name, width] : columns) {
            names.push_back(name);
            m_widths.push_back(width);
        }
        row(names);
        m_file << "  " << std::string(WIDTH - 2, '-') << "\n";
    }
    void row(const std::vector<std::string>& cells)
    {
        m_file << "  ";
        for (std::size_t i = 0; i < cells.size(); ++i) {
            if (i + 1 < cells.size()) m_file << std::setw(m_widths[i]) << cells[i] << " ";
            else m_file << cells[i];
        }
        m_file << "\n";
    }

private:
    std::filesystem::path m_path;
    std::ofstream         m_file;
    std::string           m_rule = std::string(WIDTH, '=');
    std::vector<int>      m_widths;
};

inline std::string degrees(double rad, int decimals) { return fixed(rad * TO_DEG, decimals); }

inline std::string siteText(const SkySiteConfig& s)
{
    return s.name + ", latitude " + fixed(s.lat, 6) + ", longitude " + fixed(s.lon, 6) + " deg, height "
           + fixed(s.h, 1) + " m";
}

/// Where UT1 - UTC comes from.
inline std::string ut1Text(const SkyConfig& c, bool known)
{
    if (c.ut1 == "value") return "UT1 - UTC = " + fixed(c.dut1S, 4) + " s from the config";
    return known ? "table of the IERS, error below 0.01 s"
                 : "table of the IERS; after its end the last value is kept. An error of 0.1 s turns the Sun by 1.5 arcsec";
}

} // namespace loki::geodesy::skyreport
