#pragma once

#include <loki/geodesy/skyTime.hpp>

#include <Eigen/Dense>

#include <array>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace loki::geodesy {

/// @brief Names of the tides in the files BLQ, in their order.
inline constexpr std::array<const char*, 11> BLQ_TIDES{"M2", "S2", "N2", "K2", "K1", "O1",
                                                       "P1", "Q1", "Mf", "Mm", "Ssa"};

/// @brief Movement of a station by the weight of the ocean tide, by tides.
struct OceanLoading {
    using Table = Eigen::Matrix<double, 3, 11>;

    std::string                    station;
    Table                          amplitude{Table::Zero()};    ///< Up, west, south [m].
    Table                          phase{Table::Zero()};        ///< Lag behind Greenwich [deg].
    std::optional<Eigen::Vector2d> place;   ///< Latitude, longitude [deg] from the comment lon/lat.
};

/**
 * @brief Reads a file BLQ, the format of the ocean loading service of Onsala.
 *
 * A station has its name in a line, comments begin with $$, then there are three lines of
 * amplitudes and three lines of phases, each with 11 numbers.
 *
 * @throws FileNotFoundException, ParseException with the number of the line.
 */
[[nodiscard]] std::vector<OceanLoading> readBlq(const std::filesystem::path& path);

/**
 * @brief Movement of a station by the ocean tide, by the IERS Conventions (2010), chapter 7.1.2.
 *
 * The file BLQ has only 11 tides. The response of the crust (amplitude and phase relative to the
 * tidal potential) is interpolated between their frequencies by splines and applied to 342 tides.
 */
class OceanTide {
public:

    explicit OceanTide(const OceanLoading& loading);

    /// @brief Movement east, north, up [m]; arguments are doodsonArguments().
    [[nodiscard]] Eigen::Vector3d movement(const std::array<double, 6>& arguments) const;

private:
    Eigen::Matrix<double, 3, Eigen::Dynamic> m_cos, m_sin;      ///< East, north, up by the terms [m].
};

} // namespace loki::geodesy
