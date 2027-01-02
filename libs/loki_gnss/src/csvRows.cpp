#include "csvRows.hpp"

#include <loki/core/exceptions.hpp>

#include <algorithm>
#include <limits>

using namespace loki;

namespace loki::gnss::csvrows {

namespace {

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

CsvRows::CsvRows(const std::filesystem::path& file) : m_file(file), m_in(file)
{
    if (!m_in.is_open()) throw IoException("Cannot open " + file.string());
    std::string line;
    std::getline(m_in, line);
    if (line.rfind("\xEF\xBB\xBF", 0) == 0) line.erase(0, 3);       // byte order mark of Excel
    m_separator = line.find(';') != std::string::npos ? ';' : ',';
    m_header    = split(line, m_separator);
}

std::ptrdiff_t CsvRows::column(std::initializer_list<const char*> names) const
{
    for (const char* name : names) {
        const auto at = std::find(m_header.begin(), m_header.end(), name);
        if (at != m_header.end()) return at - m_header.begin();
    }
    return -1;
}

bool CsvRows::next()
{
    std::string line;
    while (std::getline(m_in, line)) {
        ++m_row;
        if (line.find_first_not_of(" \t\r;,") == std::string::npos) continue;
        m_cells = split(line, m_separator);
        return true;
    }
    return false;
}

double CsvRows::number(std::ptrdiff_t column) const
{
    if (column < 0 || static_cast<std::size_t>(column) >= m_cells.size()
        || m_cells[static_cast<std::size_t>(column)].empty())
        return std::numeric_limits<double>::quiet_NaN();
    const std::string& cell = m_cells[static_cast<std::size_t>(column)];
    try {
        std::size_t  used = 0;
        const double v    = std::stod(cell, &used);
        if (used == cell.size()) return v;
    } catch (const std::exception&) {
        // Reported below together with a number followed by other characters.
    }
    throw ParseException("Not a number: '" + cell + "'" + where());
}

std::string CsvRows::text(std::ptrdiff_t column) const
{
    return column >= 0 && static_cast<std::size_t>(column) < m_cells.size() ? m_cells[static_cast<std::size_t>(column)] : "";
}

GpsTime CsvRows::time(std::ptrdiff_t column) const
{
    std::string text = this->text(column);
    std::replace(text.begin(), text.end(), 'T', ' ');
    if (!text.empty() && text.back() == 'Z') text.pop_back();
    constexpr std::size_t WITHOUT_SECONDS = 16;
    if (text.size() == WITHOUT_SECONDS) text += ":00";
    try {
        return GpsTime::fromTimeStamp(::TimeStamp(text));
    } catch (const std::exception&) {
        throw ParseException("Wrong time '" + text + "', expected YYYY-MM-DD hh:mm" + where());
    }
}

std::string CsvRows::where() const
{
    return ", row " + std::to_string(m_row) + " of " + m_file.string();
}

} // namespace loki::gnss::csvrows
