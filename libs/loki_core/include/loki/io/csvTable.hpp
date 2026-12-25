#pragma once

#include <filesystem>
#include <string>
#include <utility>
#include <vector>

namespace loki::io {

/**
 * @brief Semicolon CSV table built column by column.
 *
 * Used for the result tables LOKI Studio draws its plots from. Columns may
 * have different lengths: missing cells at the end of a column stay empty.
 * A single number (a threshold, a fitted parameter) is stored as a column with
 * one value, so one file holds everything a plot needs.
 */
class CsvTable {
public:
    /** @brief Adds a column of numbers; NaN is written as "nan". */
    void add(const std::string& name, const std::vector<double>& values);

    /** @brief Adds a single number as a column with one value. */
    void add(const std::string& name, double value);

    /** @brief Adds a column of texts. A semicolon in a text becomes a comma. */
    void addText(const std::string& name, const std::vector<std::string>& values);

    /**
     * @brief Writes the table, creating the directory if needed.
     *
     * @param path Output file, overwritten if it exists.
     * @throws IoException if the file cannot be written.
     */
    void write(const std::filesystem::path& path) const;

private:
    std::vector<std::pair<std::string, std::vector<std::string>>> m_columns;
};

} // namespace loki::io
