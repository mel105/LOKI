#pragma once

#include <loki/geodesy/deformationConfig.hpp>
#include <loki/geodesy/plateMotion.hpp>

#include <string>
#include <vector>

namespace loki::geodesy {

/// @brief Stations of the task "plate".
struct PlateData {
    std::vector<PlateStation> stations;
    std::vector<std::string>  plates;       ///< Names in the order of the file.
    std::string               dataset;      ///< Name for the output files.
};

/**
 * @brief Reads the stations with their velocities.
 *
 * One station in a line:
 *   name; latitude; longitude [deg]; vE; vN; sigma E; sigma N [mm/yr]; correlation; plate
 * Without vE and vN the velocity is only computed. All stations have a plate, or none has one
 * and they all belong to a single plate.
 *
 * @throws FileNotFoundException, ParseException with the number of the line, DataException,
 *         ConfigException when an excluded station is not in the file.
 */
[[nodiscard]] PlateData loadPlates(const DeformationAppConfig& cfg);

} // namespace loki::geodesy
