#pragma once

#include "textTable.hpp"

#include <Eigen/Dense>

#include <filesystem>
#include <string>
#include <vector>

/**
 * @file areaTable.hpp
 * @brief Tables with areas and with points, and a map around them (internal).
 */
namespace loki::geodesy {

/// Area with the values given in its lines.
struct NamedArea {
    std::string                  name;
    std::vector<Eigen::Vector2d> vertices;      ///< Two coordinates, or longitude, latitude.
    Cells                        values;        ///< Columns after the coordinates.
};

/// Points with names.
struct NamedPoints {
    std::vector<std::string>     ids;
    std::vector<Eigen::Vector2d> points;
};

/**
 * @brief Reads areas, one vertex in a line: name; two coordinates; values.
 *
 * The values may be in one line of the area or repeated without a change.
 *
 * @param columns  Names of the values for the messages.
 * @param geodetic Coordinates are latitude, longitude [deg].
 * @throws FileNotFoundException, ParseException; DataException if there is no area, an area is
 *         not in one block, has fewer than 3 vertices or sides that cross each other.
 */
[[nodiscard]] std::vector<NamedArea> readAreas(const std::filesystem::path& path, char delimiter,
                                               const std::vector<std::string>& columns, bool geodetic);

/**
 * @brief Reads points: name; two coordinates.
 * @throws FileNotFoundException, ParseException; DataException for no point or a repeated name.
 */
[[nodiscard]] NamedPoints readPoints(const std::filesystem::path& path, char delimiter, bool geodetic);

/**
 * @brief Nodes of a regular map around areas, row by row.
 * @param count  Nodes along the longer side.
 * @param margin Added around the areas, share of their extent.
 */
[[nodiscard]] std::vector<Eigen::Vector2d> mapNodes(const std::vector<std::vector<Eigen::Vector2d>>& areas,
                                                    bool geodetic, int count, double margin);

} // namespace loki::geodesy
