#pragma once

#include <loki/gnss/gnssTypes.hpp>

#include <filesystem>
#include <limits>
#include <vector>

namespace loki::gnss {

/// @brief Measured or modelled weather at one time; NaN = not in the file.
struct MeteoEpoch {
    GpsTime time;
    double  pressureHpa {std::numeric_limits<double>::quiet_NaN()};
    double  temperatureK{std::numeric_limits<double>::quiet_NaN()};
    double  meanTempK   {std::numeric_limits<double>::quiet_NaN()};
};

/**
 * @brief Actual pressure, and possibly temperature, near the antenna.
 *
 * The CSV file has a header and the columns time or mjd (UTC), pressure_hpa and
 * the optional temperature_c and mean_temperature_k. Time is written as
 * YYYY-MM-DD hh:mm[:ss], the letters T and Z of ISO 8601 are accepted. Columns are separated by semicolons or
 * commas.
 */
class MeteoSeries {
public:
    /// Longest distance of two epochs with interpolation: weather models have steps of 6 h.
    static constexpr double MAX_GAP_S = 6.0 * 3600.0;

    /// @throws IoException, ParseException, DataException
    explicit MeteoSeries(const std::filesystem::path& csv);

    /// @brief Values computed from a weather model. @throws DataException when empty
    explicit MeteoSeries(std::vector<MeteoEpoch> epochs);

    /// @brief Linear interpolation; NaN outside of the data and in gaps over MAX_GAP_S.
    [[nodiscard]] MeteoEpoch at(const GpsTime& time) const;

    /// @brief Epochs in the order of time.
    [[nodiscard]] const std::vector<MeteoEpoch>& epochs() const { return m_epochs; }

private:
    void _sort();

    std::vector<MeteoEpoch> m_epochs;
};

/**
 * @brief Pressure at another height.
 * @param pressureHpa  Pressure at the barometer [hPa].
 * @param temperatureK Temperature at the barometer [K].
 * @param riseM        Height of the new place over the barometer [m].
 */
double pressureAtHeight(double pressureHpa, double temperatureK, double riseM);

} // namespace loki::gnss
