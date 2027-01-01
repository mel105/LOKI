#include <loki/geodesy/deformationLoader.hpp>

#include "textTable.hpp"

#include <loki/core/exceptions.hpp>
#include <loki/core/logger.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <unordered_map>
#include <utility>

using namespace loki;

namespace loki::geodesy {

namespace {

constexpr std::size_t ANY_COUNT = std::numeric_limits<std::size_t>::max();
const std::string     POSITIONS = "_positions";

/// Coordinates of one epoch as they are in the file.
struct Epoch {
    std::vector<std::string>                     ids;
    std::unordered_map<std::string, std::size_t> rows;
    std::vector<Eigen::Vector2d>                 positions;
    Eigen::MatrixXd                              covariance;
    bool                                         isFree{false};
    bool                                         estimatedVariance{false};
    int                                          redundancy{0};
};

Eigen::Index at(std::size_t p) { return static_cast<Eigen::Index>(2 * p); }

bool endsWith(const std::string& text, const std::string& end)
{
    return text.size() >= end.size() && text.compare(text.size() - end.size(), end.size(), end) == 0;
}

std::filesystem::path locate(const DeformationAppConfig& cfg, const std::string& file)
{
    const std::filesystem::path p(file);
    if (p.is_absolute()) return p;
    const std::filesystem::path input = cfg.workspace / "INPUT" / p;
    const std::filesystem::path result = cfg.csvDir / p;
    return !std::filesystem::exists(input) && std::filesystem::exists(result) ? result : input;
}

/// Correlations between all points of an adjusted network.
void readCovariance(const std::filesystem::path& path, char delimiter, const std::string& axes, Epoch& e)
{
    // "P3 E" -> row of the matrix
    const std::string letters = axes == "yx" ? "YX" : "EN";
    const auto        row     = [&](const std::string& name, const std::string& where) {
        const std::size_t gap  = name.size() < 3 ? 0 : name.size() - 2;
        const auto        axis = letters.find(name.empty() ? ' ' : name.back());
        const auto        it   = e.rows.find(name.substr(0, gap));
        if (gap == 0 || name[gap] != ' ' || axis == std::string::npos || it == e.rows.end()) {
            throw ParseException(where + ": unknown coordinate '" + name + "'.");
        }
        return at(it->second) + static_cast<Eigen::Index>(axis);
    };
    bool header = true;
    readLines(path, delimiter, ANY_COUNT, [&](const Cells& cells) {
        if (header) {
            header = false;
            return;
        }
        if (!cells.has(0) || !cells.has(1)) {
            throw ParseException(cells.where + ": two coordinates are needed.");
        }
        const Eigen::Index i = row(cells.text[0], cells.where);
        const Eigen::Index k = row(cells.text[1], cells.where);
        e.covariance(i, k) = e.covariance(k, i) = cells.number(2, "the covariance");
    });
}

Epoch readEpoch(const std::filesystem::path& path, char delimiter, const std::string& axes)
{
    Epoch                                        e;
    std::vector<Eigen::Matrix2d>                 blocks;
    std::unordered_map<std::string, std::size_t> columns;       // of a result of loki_network
    bool                                         first = true;
    const auto add = [&](const Cells& cells, const Eigen::Vector2d& position, const Eigen::Matrix2d& c) {
        if (!e.rows.emplace(cells.text[0], e.ids.size()).second) {
            throw DataException(cells.where + ": point '" + cells.text[0] + "' is twice in the file.");
        }
        e.ids.push_back(cells.text[0]);
        e.positions.push_back(position);
        blocks.push_back(c);
    };
    readLines(path, delimiter, ANY_COUNT, [&](const Cells& cells) {
        const bool isFirst = std::exchange(first, false);
        if (isFirst && std::find(cells.text.begin(), cells.text.end(), "sigma_up_m") != cells.text.end()) {
            throw DataException(path.filename().string() + " is a network in space, movements are "
                                "computed only from horizontal networks.");
        }
        if (isFirst && std::find(cells.text.begin(), cells.text.end(), "sigma_x_m") != cells.text.end()) {
            for (std::size_t i = 0; i < cells.text.size(); ++i) columns.emplace(cells.text[i], i);
            for (const char* name : {"point", "x_m", "y_m", "sigma_y_m", "axes", "datum", "redundancy",
                                     "variance"}) {
                if (!columns.contains(name)) {
                    throw ParseException(cells.where + ": the column '" + name + "' is missing. "
                                         "Compute the network again with this version of LOKI.");
                }
            }
            return;
        }
        if (!cells.has(0)) throw ParseException(cells.where + ": the name of the point is missing.");
        if (columns.empty()) {
            constexpr std::size_t COUNT = 6;
            if (cells.text.size() > COUNT) {
                throw ParseException(cells.where + ": at most 6 columns are expected.");
            }
            add(cells, {cells.number(1, "the first coordinate"), cells.number(2, "the second coordinate")},
                planCovariance(cells, 3));
            return;
        }
        if (e.ids.empty()) {        // values common for the whole network
            const auto text = [&](const char* name) { return cells.text.at(columns.at(name)); };
            if (!cells.has(columns.at("variance"))) {
                throw ParseException(cells.where + ": the settings of the network are missing.");
            }
            if (text("axes") != axes) {
                throw DataException(path.filename().string() + " has the axes \"" + text("axes")
                                    + "\", but deformation.plane_axes is \"" + axes + "\".");
            }
            e.isFree            = text("datum") == "free";
            e.estimatedVariance = text("variance") == "a_posteriori";
            e.redundancy        = static_cast<int>(cells.number(columns.at("redundancy"), "the redundancy"));
        }
        const Eigen::Vector2d sigma(cells.number(columns.at("sigma_x_m"), "the first accuracy"),
                                    cells.number(columns.at("sigma_y_m"), "the second accuracy"));
        add(cells, {cells.number(columns.at("x_m"), "the first coordinate"),
                    cells.number(columns.at("y_m"), "the second coordinate")},
            sigma.cwiseAbs2().asDiagonal());
    });
    if (e.ids.empty()) throw DataException("No points in '" + path.string() + "'");

    e.covariance = Eigen::MatrixXd::Zero(at(e.ids.size()), at(e.ids.size()));
    for (std::size_t p = 0; p < blocks.size(); ++p) e.covariance.block<2, 2>(at(p), at(p)) = blocks[p];
    if (!columns.empty()) {
        std::string stem = path.stem().string();
        if (endsWith(stem, POSITIONS)) stem.resize(stem.size() - POSITIONS.size());
        const std::filesystem::path other = path.parent_path() / (stem + "_covariance.csv");
        if (std::filesystem::exists(other)) {
            readCovariance(other, delimiter, axes, e);
        } else {
            LOKI_WARNING("DeformationLoader: '" + other.filename().string() + "' is not next to the "
                         "positions, correlations of the points are taken as zero.");
        }
    }
    return e;
}

Eigen::MatrixXd pick(const Epoch& e, const std::vector<std::size_t>& rows)
{
    Eigen::MatrixXd out(at(rows.size()), at(rows.size()));
    for (std::size_t i = 0; i < rows.size(); ++i) {
        for (std::size_t k = 0; k < rows.size(); ++k) {
            out.block<2, 2>(at(i), at(k)) = e.covariance.block<2, 2>(at(rows[i]), at(rows[k]));
        }
    }
    return out;
}

std::string datasetName(const std::filesystem::path& path)
{
    std::string       name   = path.stem().string();
    const std::string prefix = "network_";
    if (endsWith(name, POSITIONS) && name.starts_with(prefix)) {
        name = name.substr(prefix.size(), name.size() - prefix.size() - POSITIONS.size());
    }
    return name;
}

} // namespace

DeformationData loadEpochs(const DeformationAppConfig& cfg)
{
    const DeformationConfig&    c     = cfg.deformation;
    const std::filesystem::path path1 = locate(cfg, c.epoch1.file);
    const std::filesystem::path path2 = locate(cfg, c.epoch2.file);
    const Epoch                 a     = readEpoch(path1, c.epoch1.delimiter[0], c.planeAxes);
    const Epoch                 b     = readEpoch(path2, c.epoch2.delimiter[0], c.planeAxes);

    DeformationData          out;
    std::vector<std::size_t> rows1, rows2;
    for (std::size_t p = 0; p < a.ids.size(); ++p) {
        const auto it = b.rows.find(a.ids[p]);
        if (it == b.rows.end()) {
            out.onlyFirst.push_back(a.ids[p]);
            continue;
        }
        out.ids.push_back(a.ids[p]);
        out.first.push_back(a.positions[p]);
        out.second.push_back(b.positions[it->second]);
        rows1.push_back(p);
        rows2.push_back(it->second);
    }
    for (const std::string& id : b.ids) {
        if (!a.rows.contains(id)) out.onlySecond.push_back(id);
    }
    if (out.ids.empty()) throw DataException("The two epochs have no point with the same name.");
    out.covariance1 = pick(a, rows1);
    out.covariance2 = pick(b, rows2);
    out.freeNetwork = a.isFree || b.isFree;
    if (a.estimatedVariance && b.estimatedVariance) out.dof = a.redundancy + b.redundancy;
    out.dataset = datasetName(path2);
    LOKI_INFO("DeformationLoader: " + std::to_string(out.ids.size()) + " points in both epochs, "
              + std::to_string(out.onlyFirst.size() + out.onlySecond.size()) + " only in one");
    return out;
}

} // namespace loki::geodesy
