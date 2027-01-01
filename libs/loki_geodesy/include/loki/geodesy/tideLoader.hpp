#pragma once

#include <loki/geodesy/coordTransform.hpp>
#include <loki/geodesy/deformationConfig.hpp>
#include <loki/geodesy/oceanTide.hpp>

#include <optional>
#include <string>
#include <vector>

namespace loki::geodesy {

/// @brief Point where the tide is wanted.
struct TidePoint {
    std::string                 name;
    GeodPoint                   place{};    ///< WGS84 [deg, m].
    std::optional<OceanLoading> ocean;
};

/// @brief Points of the task "tide".
struct TideData {
    std::vector<TidePoint> points;
    std::string            dataset;         ///< Name for the output files.
};

/**
 * @brief Reads the points and their ocean loading.
 *
 * Points, one in a line: name; latitude; longitude [deg]; height [m], the height may be missing.
 * The ocean loading of a point is the station with the same name, large and small letters are equal.
 *
 * @throws FileNotFoundException, ParseException with the number of the line; DataException for no
 *         point, a repeated name or a point that is not in the file of the ocean loading.
 */
[[nodiscard]] TideData loadTides(const DeformationAppConfig& cfg);

} // namespace loki::geodesy
