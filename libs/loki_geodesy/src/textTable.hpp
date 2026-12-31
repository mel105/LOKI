#pragma once

#include <Eigen/Dense>

#include <cstddef>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

/**
 * @file textTable.hpp
 * @brief Text tables with rows of different lengths (internal).
 */
namespace loki::geodesy {

/// Cells of one line without spaces and quotes around them; empty cells at the end are left out.
struct Cells {
    std::vector<std::string> text;
    std::string              where;     ///< File and line for the messages.

    /// True if the line has the cell and it is not empty.
    [[nodiscard]] bool has(std::size_t i) const { return i < text.size() && !text[i].empty(); }

    /// Number in the cell; throws ParseException with the description `what`.
    [[nodiscard]] double number(std::size_t i, const std::string& what) const;
};

/**
 * @brief Calls handle for every line that is not empty and does not begin with #.
 * @throws FileNotFoundException; ParseException for a line with more than maxCells cells.
 */
void readLines(const std::filesystem::path& path, char delimiter, std::size_t maxCells,
               const std::function<void(const Cells&)>& handle);

/// Covariance [m^2] from the cells sigma, sigma [mm], correlation (0 if it is missing).
[[nodiscard]] Eigen::Matrix2d planCovariance(const Cells& cells, std::size_t first);

} // namespace loki::geodesy
