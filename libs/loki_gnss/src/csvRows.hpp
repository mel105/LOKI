#pragma once

/**
 * @file csvRows.hpp
 * @brief Reading of CSV files with weather, columns are found by their names (internal).
 */

#include <loki/gnss/gnssTypes.hpp>

#include <cstddef>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <string>
#include <vector>

namespace loki::gnss::csvrows {

/**
 * @brief Rows of a CSV file with a header, separated by semicolons or commas.
 */
class CsvRows {
public:
    /// @throws IoException
    explicit CsvRows(const std::filesystem::path& file);

    /// @brief Position of the first of these names in the header, -1 = none.
    [[nodiscard]] std::ptrdiff_t column(std::initializer_list<const char*> names) const;

    /// @brief Moves to the next row that is not empty; false at the end.
    bool next();

    /// @brief Number in this row; NaN for an empty cell or a column of -1. @throws ParseException
    [[nodiscard]] double number(std::ptrdiff_t column) const;

    /// @brief Text in this row, empty for a column of -1.
    [[nodiscard]] std::string text(std::ptrdiff_t column) const;

    /// @brief UTC time YYYY-MM-DD hh:mm[:ss], also with T and Z. @throws ParseException
    [[nodiscard]] GpsTime time(std::ptrdiff_t column) const;

    /// @brief Text for error messages: row and file.
    [[nodiscard]] std::string where() const;

private:
    std::filesystem::path    m_file;
    std::ifstream            m_in;
    char                     m_separator{','};
    std::vector<std::string> m_header, m_cells;
    int                      m_row{1};
};

} // namespace loki::gnss::csvrows
