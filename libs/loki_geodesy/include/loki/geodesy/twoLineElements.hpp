#pragma once

#include <loki/geodesy/skyTime.hpp>

#include <filesystem>
#include <string>
#include <vector>

namespace loki::geodesy {

/**
 * @brief Two-line elements (TLE): mean elements of a satellite for the model SGP4.
 *
 * They are not osculating elements, only SGP4 may use them.
 */
struct TwoLineElements {
    std::string name;                   ///< From the line before, or the catalogue number.
    std::string number;                 ///< Catalogue number.
    SkyTime     epoch;
    double      meanMotionRate{0.0};    ///< Half of the change of the mean motion [rev/day^2].
    double      meanMotionRate2{0.0};   ///< Sixth of its second derivative [rev/day^3].
    double      drag{0.0};              ///< B* [1 / radius of the Earth].
    double      inclination{0.0};       ///< [rad]
    double      node{0.0};              ///< [rad]
    double      eccentricity{0.0};
    double      perigee{0.0};           ///< [rad]
    double      meanAnomaly{0.0};       ///< [rad]
    double      meanMotion{0.0};        ///< [rev/day]
};

/**
 * @brief Reads the two lines.
 * @param where Place of the text for the messages.
 * @throws ParseException for a line that is too short, a wrong number, or a wrong check sum.
 */
[[nodiscard]] TwoLineElements parseTle(const std::string& name, const std::string& line1, const std::string& line2,
                                       const std::string& where = "TLE");

/**
 * @brief Reads a file with two-line elements, with or without lines with names.
 * @throws FileNotFoundException, ParseException; DataException for a file without elements.
 */
[[nodiscard]] std::vector<TwoLineElements> loadTles(const std::filesystem::path& path);

} // namespace loki::geodesy
