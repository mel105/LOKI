#pragma once

#include <loki/geodesy/deformationConfig.hpp>
#include <loki/geodesy/miningSubsidence.hpp>

#include <Eigen/Dense>

#include <string>
#include <vector>

namespace loki::geodesy {

/// @brief Mined panels and points in a plane, metres.
struct MiningData {
    std::vector<MinedPanel>      panels;
    std::vector<std::string>     ids;           ///< Points where the deformation is wanted.
    std::vector<Eigen::Vector2d> points;
    bool                         timed{false};  ///< The panels have the time of mining.
    std::vector<double>          dates;         ///< Of the maps, growing [year].
    std::string                  dataset;       ///< Name for the output files.
};

/**
 * @brief Year with decimals from "2027-06-30" (start of the day) or "2027.5".
 * @throws ParseException, the message begins with where.
 */
[[nodiscard]] double decimalYear(const std::string& text, const std::string& where);

/// @brief Date "2027-06-30" of a year with decimals.
[[nodiscard]] std::string dateText(double year);

/**
 * @brief Reads the panels and the points.
 *
 * Panels, one vertex in a line, in order around the panel, the face starts at the first side:
 *   name; two coordinates [m]; thickness [m]; depth [m]; start; end of mining; subsidence factor
 * The values can be only in the first line of a panel. Without the end the panel is mined at
 * once. Points: name; two coordinates.
 *
 * @throws FileNotFoundException, ParseException with the number of the line; DataException,
 *         also when only some panels have a time.
 */
[[nodiscard]] MiningData loadMining(const DeformationAppConfig& cfg);

} // namespace loki::geodesy
