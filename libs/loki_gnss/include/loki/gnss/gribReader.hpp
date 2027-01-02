#pragma once

#include <loki/gnss/gnssTypes.hpp>

#include <filesystem>
#include <vector>

namespace loki::gnss {

/// @brief One field of a weather model on a regular grid of latitude and longitude.
struct GribField {
    int     parameter   {0};        ///< Number in the ECMWF table 128: 129 = geopotential, 130 = temperature, 133 = humidity.
    bool    surface     {false};    ///< On the ground; otherwise on a pressure level.
    double  levelHpa    {0.0};
    GpsTime time;                   ///< GPS time of the UTC date in the file.
    int     rows        {0};        ///< Latitudes, from the north to the south.
    int     columns     {0};        ///< Longitudes, from the west to the east.
    double  northDeg    {0.0};
    double  westDeg     {0.0};      ///< -180 to 180.
    double  latStepDeg  {0.0};
    double  lonStepDeg  {0.0};
    std::vector<double> values;     ///< Row by row; NaN = no value.

    [[nodiscard]] double at(int row, int column) const
    {
        return values[static_cast<std::size_t>(row) * static_cast<std::size_t>(columns) + static_cast<std::size_t>(column)];
    }
};

/**
 * @brief Reads a GRIB file of ERA5 from the Climate Data Store.
 *
 * Knows GRIB edition 1 with a regular grid of latitude and longitude and simple
 * packing, which is the format of ERA5 on pressure levels.
 *
 * @throws IoException, ParseException for a damaged file or another kind of GRIB.
 */
std::vector<GribField> readGrib(const std::filesystem::path& file);

} // namespace loki::gnss
