#pragma once

#include <cstddef>
#include <filesystem>
#include <string>
#include <vector>

namespace loki::geodesy {

/**
 * @brief Regular grid of corrections read from a GeoTIFF file.
 *
 * Reads the subset of TIFF used by the geodetic grids of PROJ-data: 32-bit
 * floating point samples in strips or tiles, uncompressed, deflate or LZW,
 * with or without the floating point predictor. The value belongs to the node,
 * x grows to the east and y to the north.
 */
class GeodeticGrid {
public:

    /**
     * @brief Reads the first image of a file.
     * @throws FileNotFoundException if the file does not exist.
     * @throws ParseException if it is not a grid of the supported kind.
     */
    explicit GeodeticGrid(const std::filesystem::path& path);

    /// @brief Bilinear interpolation of one band.
    /// @throws DataException outside the grid or where it has no value.
    [[nodiscard]] double bilinear(double x, double y, std::size_t band = 0) const;

    /// @brief Biquadratic interpolation (3 x 3 nodes around the nearest one) of one band.
    /// @throws DataException outside the grid or where it has no value.
    [[nodiscard]] double biquadratic(double x, double y, std::size_t band = 0) const;

    /// @brief Name of the file without the directory.
    [[nodiscard]] const std::string& name() const noexcept { return m_name; }

private:
    std::string        m_name;
    std::size_t        m_width{0};
    std::size_t        m_height{0};
    std::size_t        m_bands{0};
    double             m_west{0.0};
    double             m_north{0.0};
    double             m_stepX{0.0};
    double             m_stepY{0.0};
    std::vector<float> m_values;       ///< Band after band, rows from the north.

    /// Position in columns and rows.
    struct Cell { double column, row; };

    [[nodiscard]] Cell   _locate(double x, double y) const;
    [[nodiscard]] double _node(std::size_t column, std::size_t row, std::size_t band) const;
};

/**
 * @brief Full path of an official grid.
 *
 * Looks into data/grids of $LOKI_ROOT (set by LOKI Studio) and of the source
 * tree of the build. CMake downloads the grids there, see cmake/GeodeticGrids.cmake.
 *
 * @throws FileNotFoundException with instructions when the grid is missing.
 */
[[nodiscard]] std::filesystem::path findGrid(const std::string& name);

} // namespace loki::geodesy
