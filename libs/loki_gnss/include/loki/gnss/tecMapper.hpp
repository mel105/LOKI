#pragma once

#include <loki/gnss/ionoConfig.hpp>
#include <loki/gnss/stationTec.hpp>
#include <loki/math/krigingTypes.hpp>

#include <cstddef>
#include <limits>
#include <memory>
#include <string>
#include <vector>

namespace loki::gnss {

/// @brief Interpolation of TEC between the pierce points.
enum class TecMethod {
    IDW,        ///< Mean of the nearest points, weights 1 / distance^power.
    TPS,        ///< Smoothing thin-plate spline.
    KRIGING     ///< Kriging with a slope and an exponential covariance.
};

/// @brief All methods in the order of the protocol.
inline const std::vector<TecMethod> TEC_METHODS{TecMethod::IDW, TecMethod::TPS, TecMethod::KRIGING};

/// @brief "idw", "tps" or "kriging". @throws ConfigException for another text.
TecMethod tecMethodFromString(const std::string& name);

/// @brief Name as in the config.
std::string tecMethodName(TecMethod method);

/// @brief Vertical TEC where one signal crosses the ionosphere at the time of a map.
struct TecPoint {
    std::size_t station{0};         ///< Index of the station.
    std::string satellite;
    PiercePoint pierce;
    double      x{0.0}, y{0.0};     ///< On an equal-area map [km].
    double      vtecTecu{0.0};
    bool        used{true};         ///< False = an extreme value, left out.
};

/// @brief Points of one map.
struct TecEpoch {
    GpsTime               time;
    std::vector<TecPoint> points;
};

/// @brief Interpolated TEC.
struct TecValue {
    double vtecTecu {std::numeric_limits<double>::quiet_NaN()};   ///< NaN = too far from all points.
    double sigmaTecu{std::numeric_limits<double>::quiet_NaN()};   ///< From kriging, otherwise NaN.
};

/// @brief One regional map, rows from the south to the north, columns from the west to the east.
struct TecGrid {
    GpsTime                            time;
    std::vector<double>                latDeg, lonDeg;
    std::vector<std::vector<TecValue>> values;

    /// @brief Bilinear value, NaN outside or next to an empty point.
    [[nodiscard]] double at(double latDeg, double lonDeg) const;
};

/// @brief Name and TEC of a station for the map.
struct TecStation {
    std::string             name;
    const StationTecResult* tec{nullptr};
};

/**
 * @brief Regional maps of vertical TEC from the pierce points of several stations.
 *
 * Values of one station share the error of the bias of its receiver, so the
 * accuracy is checked by leaving out whole stations. Extreme values are those
 * that disagree with the map computed without their station.
 */
class TecMapper {
public:
    /**
     * @brief Collects the points, leaves out the extreme ones and finds the variogram.
     * @param stations TEC of every station; it is not needed after the construction.
     * @param times    Times of the maps.
     * @param cfg      Settings of the map.
     * @param maxGapS  Two samples of a signal farther from each other are not connected [s].
     * @throws DataException for less than 3 stations or when no time has enough points.
     */
    TecMapper(const std::vector<TecStation>& stations, const std::vector<GpsTime>& times, const IonoMapConfig& cfg,
              double maxGapS);
    ~TecMapper();
    TecMapper(TecMapper&&) noexcept;
    TecMapper& operator=(TecMapper&&) noexcept;

    /// @brief Times with enough points, and their points.
    [[nodiscard]] const std::vector<TecEpoch>& epochs() const;

    /// @brief TEC at a place, for epochs()[epoch].
    [[nodiscard]] TecValue at(std::size_t epoch, double latDeg, double lonDeg, TecMethod method) const;

    /// @brief Map of the area of the config.
    [[nodiscard]] TecGrid grid(std::size_t epoch, TecMethod method) const;

    /// @brief TEC at every point of an epoch computed without its station; NaN where nothing is near.
    [[nodiscard]] std::vector<double> withoutStation(std::size_t epoch, TecMethod method) const;

    /// @brief The same for the nearest points with another power of the distance.
    [[nodiscard]] std::vector<double> withoutStationIdw(std::size_t epoch, double power) const;

    /// @brief Common variogram of all maps, distances in km.
    [[nodiscard]] const loki::math::VariogramFitResult& variogram() const;

    /// @brief Smoothing of the thin-plate spline with the smallest errors at left out stations.
    [[nodiscard]] double smoothing() const;

private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
};

} // namespace loki::gnss
