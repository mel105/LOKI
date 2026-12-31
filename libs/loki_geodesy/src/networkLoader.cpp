#include <loki/geodesy/networkLoader.hpp>

#include <loki/core/exceptions.hpp>
#include <loki/core/logger.hpp>

#include <cmath>
#include <cstddef>
#include <fstream>
#include <functional>

using namespace loki;

namespace loki::geodesy {

namespace {

/// Cells of one line without spaces and quotes around them.
struct Cells {
    std::vector<std::string> text;
    std::string              where;     // file and line for the messages

    [[nodiscard]] bool has(std::size_t i) const { return i < text.size() && !text[i].empty(); }

    [[nodiscard]] double number(std::size_t i, const std::string& what) const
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
};

std::filesystem::path resolve(const AppConfig& cfg, const std::string& file)
{
    const std::filesystem::path p(file);
    return p.is_absolute() ? p : cfg.workspace / "INPUT" / p;
}

void readLines(const std::filesystem::path& path, char delimiter, std::size_t maxCells,
               const std::function<void(const Cells&)>& handle)
{
    std::ifstream file(path);
    if (!file.is_open()) {
        throw FileNotFoundException("NetworkLoader: cannot open '" + path.string() + "'");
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

} // namespace

NetworkData loadNetwork(const NetworkAppConfig& cfg)
{
    const NetworkConfig&        c = cfg.network;
    NetworkData                 out;
    const std::filesystem::path pointsPath = resolve(cfg, c.points.file);
    out.observationsPath                   = resolve(cfg, c.observations.file);

    readLines(pointsPath, c.points.delimiter[0], 5, [&](const Cells& cells) {
        NetworkPointRow p;
        if (!cells.has(0)) throw ParseException(cells.where + ": the name of the point is missing.");
        p.id = cells.text[0];
        if (cells.has(1)) p.height = cells.number(1, "the height");
        if (cells.has(2)) p.sigmaMm = cells.number(2, "the accuracy of the height");
        if (p.sigmaMm < 0.0 || (cells.has(2) && !p.height)) {
            throw ParseException(cells.where + ": the accuracy must not be negative and needs a "
                                 "height.");
        }
        if (cells.has(3) || cells.has(4)) {
            p.plan = Eigen::Vector2d(cells.number(3, "the first plan coordinate"),
                                     cells.number(4, "the second plan coordinate"));
        }
        out.points.push_back(std::move(p));
    });
    readLines(out.observationsPath, c.observations.delimiter[0], 4, [&](const Cells& cells) {
        if (!cells.has(0) || !cells.has(1)) {
            throw ParseException(cells.where + ": the names of both points are needed.");
        }
        NetworkObservationRow o{cells.text[0], cells.text[1],
                                cells.number(2, "the height difference"),
                                cells.number(3, "the length, number of setups or accuracy")};
        if (!(o.weight > 0.0)) {
            throw ParseException(cells.where + ": the fourth column must be positive.");
        }
        out.observations.push_back(std::move(o));
    });
    if (out.observations.empty()) {
        throw DataException("NetworkLoader: no measurements in '" + out.observationsPath.string()
                            + "'");
    }
    LOKI_INFO("NetworkLoader: loaded " + std::to_string(out.points.size()) + " points and "
              + std::to_string(out.observations.size()) + " height differences");
    return out;
}

} // namespace loki::geodesy
