#include "textTable.hpp"

#include <loki/core/exceptions.hpp>

#include <cmath>
#include <fstream>

using namespace loki;

namespace loki::geodesy {

namespace {

constexpr double MM = 1.0e-3;

} // namespace

double Cells::number(std::size_t i, const std::string& what) const
{
    if (!has(i)) throw ParseException(where + ": " + what + " is missing.");
    std::size_t used  = 0;
    double      value = 0.0;
    try {
        value = std::stod(text[i], &used);
    } catch (const std::exception&) {
        used = 0;
    }
    if (used != text[i].size() || !std::isfinite(value)) {
        throw ParseException(where + ": " + what + " '" + text[i] + "' is not a number.");
    }
    return value;
}

void readLines(const std::filesystem::path& path, char delimiter, std::size_t maxCells,
               const std::function<void(const Cells&)>& handle)
{
    std::ifstream file(path);
    if (!file.is_open()) {
        throw FileNotFoundException("Cannot open '" + path.string() + "'");
    }
    constexpr const char* BLANK = " \t\r\"";
    std::string           line;
    for (int number = 1; std::getline(file, line); ++number) {
        const std::size_t begin = line.find_first_not_of(BLANK);
        if (begin == std::string::npos || line[begin] == '#') continue;
        Cells cells;
        cells.where = path.filename().string() + ", line " + std::to_string(number);
        for (std::size_t from = 0; from != std::string::npos;) {
            const std::size_t end  = line.find(delimiter, from);
            const std::string cell = line.substr(from, end - from);
            const std::size_t a    = cell.find_first_not_of(BLANK);
            const std::size_t b    = cell.find_last_not_of(BLANK);
            cells.text.push_back(a == std::string::npos ? "" : cell.substr(a, b - a + 1));
            from = end == std::string::npos ? end : end + 1;
        }
        while (!cells.text.empty() && cells.text.back().empty()) cells.text.pop_back();
        if (cells.text.size() > maxCells) {
            throw ParseException(cells.where + ": at most " + std::to_string(maxCells)
                                 + " columns are expected, it has "
                                 + std::to_string(cells.text.size()) + ".");
        }
        if (cells.text.empty()) continue;
        handle(cells);
    }
}

/// Covariance [m^2] from the cells sigma, sigma [mm], correlation (0 if it is missing).
Eigen::Matrix2d planCovariance(const Cells& cells, std::size_t first)
{
    const double a   = MM * cells.number(first, "the first accuracy");
    const double b   = MM * cells.number(first + 1, "the second accuracy");
    const double rho = cells.has(first + 2) ? cells.number(first + 2, "the correlation") : 0.0;
    if (!(a > 0.0 && b > 0.0 && std::abs(rho) < 1.0)) {
        throw ParseException(cells.where + ": the accuracy must be positive and the correlation "
                             "between -1 and 1.");
    }
    Eigen::Matrix2d c;
    c << a * a, rho * a * b, rho * a * b, b * b;
    return c;
}

} // namespace loki::geodesy
