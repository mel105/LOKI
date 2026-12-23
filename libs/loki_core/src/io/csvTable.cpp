#include <loki/io/csvTable.hpp>

#include <loki/core/exceptions.hpp>
#include <loki/core/logger.hpp>

#include <algorithm>
#include <cmath>
#include <fstream>
#include <iomanip>
#include <sstream>

using namespace loki;

namespace loki::io {

namespace {

constexpr char DELIMITER = ';';
constexpr int  PRECISION = 15;      // keeps an MJD to better than 1 ms

std::string formatNumber(double value)
{
    // The runtime prints NaN differently on Windows, e.g. "-nan(ind)".
    if (std::isnan(value)) return "nan";
    std::ostringstream oss;
    oss << std::setprecision(PRECISION) << value;
    return oss.str();
}

std::string cleanText(std::string text)
{
    std::replace(text.begin(), text.end(), DELIMITER, ',');
    std::replace(text.begin(), text.end(), '\n', ' ');
    return text;
}

} // namespace

void CsvTable::add(const std::string& name, const std::vector<double>& values)
{
    std::vector<std::string> cells;
    cells.reserve(values.size());
    for (const double v : values) cells.push_back(formatNumber(v));
    m_columns.emplace_back(cleanText(name), std::move(cells));
}

void CsvTable::add(const std::string& name, double value)
{
    add(name, std::vector<double>{value});
}

void CsvTable::addText(const std::string& name, const std::vector<std::string>& values)
{
    std::vector<std::string> cells;
    cells.reserve(values.size());
    for (const std::string& v : values) cells.push_back(cleanText(v));
    m_columns.emplace_back(cleanText(name), std::move(cells));
}

void CsvTable::write(const std::filesystem::path& path) const
{
    if (path.has_parent_path()) {
        std::error_code ec;         // a failure shows up when the file is opened
        std::filesystem::create_directories(path.parent_path(), ec);
    }
    std::ofstream ofs(path);
    if (!ofs.is_open()) {
        throw IoException("CsvTable: cannot write '" + path.string() + "'.");
    }

    std::size_t nRows = 0;
    for (std::size_t c = 0; c < m_columns.size(); ++c) {
        if (c > 0) ofs << DELIMITER;
        ofs << m_columns[c].first;
        nRows = std::max(nRows, m_columns[c].second.size());
    }
    ofs << "\n";

    for (std::size_t r = 0; r < nRows; ++r) {
        for (std::size_t c = 0; c < m_columns.size(); ++c) {
            if (c > 0) ofs << DELIMITER;
            if (r < m_columns[c].second.size()) ofs << m_columns[c].second[r];
        }
        ofs << "\n";
    }

    ofs.flush();
    if (!ofs) {
        throw IoException("CsvTable: writing '" + path.string() + "' failed.");
    }
    LOKI_INFO("CSV written: " + path.string());
}

} // namespace loki::io
