#pragma once

#include <loki/gnss/gribReader.hpp>
#include <loki/gnss/weatherProfile.hpp>

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace loki::gnss {

/**
 * @brief Weather model on pressure levels over an area (GRIB files of ERA5).
 */
class WeatherGrid {
public:
    /**
     * @brief Reads geopotential, temperature and specific humidity of all levels and times.
     * @param levels  GRIB file with the pressure levels.
     * @param ground  GRIB file with the geopotential of the ground; empty = the terrain is not known.
     * @throws IoException, ParseException, DataException when a field is missing.
     */
    explicit WeatherGrid(const std::filesystem::path& levels, const std::filesystem::path& ground = {});

    [[nodiscard]] const std::vector<GpsTime>& times() const { return m_times; }

    [[nodiscard]] bool covers(double latDeg, double lonDeg) const;

    /// @brief Profile over a place, interpolated between the 4 nearest points of the grid on every level.
    [[nodiscard]] WeatherEpoch profile(std::size_t time, double latDeg, double lonDeg) const;

    /// @brief Height of the terrain of the model over the sea level [m]; empty when it is not known.
    [[nodiscard]] std::optional<double> terrainM(double latDeg, double lonDeg) const;

    [[nodiscard]] double northDeg() const { return m_shape.northDeg; }
    [[nodiscard]] double southDeg() const { return m_shape.northDeg - m_shape.latStepDeg * (m_shape.rows - 1); }
    [[nodiscard]] double westDeg() const { return m_shape.westDeg; }
    [[nodiscard]] double eastDeg() const { return m_shape.westDeg + m_shape.lonStepDeg * (m_shape.columns - 1); }

private:
    /// Three fields of one level at one time.
    struct Level {
        double    pressureHpa{0.0};
        GribField height, temperature, humidity;
    };
    double _interpolate(const GribField& f, double latDeg, double lonDeg) const;

    std::vector<GpsTime>            m_times;
    std::vector<std::vector<Level>> m_levels;       ///< For every time, from the ground up.
    GribField                       m_shape;        ///< Grid without values.
    std::optional<GribField>        m_ground;
};

} // namespace loki::gnss
