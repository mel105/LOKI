#pragma once

#include <loki/gnss/gnssTypes.hpp>

#include <filesystem>
#include <vector>

namespace loki::gnss {

/// @brief State of the atmosphere on one pressure level.
struct WeatherLevel {
    double pressureHpa      {0.0};
    double heightM          {0.0};      ///< Geopotential height (geopotential / 9.80665) [m].
    double temperatureK     {0.0};
    double specificHumidity {0.0};      ///< [kg/kg].
};

/// @brief Vertical profile of a weather model at one time, levels from the lowest up.
struct WeatherEpoch {
    GpsTime                   time;
    std::vector<WeatherLevel> levels;
};

/**
 * @brief Decay of water vapour and wet delay with height (Dousa and Elias 2014).
 *
 * e / e0 = (P / P0)^(lambda + 1),  ZWD / ZWD0 = (P / P0)^(gamma + 1). Both are
 * fitted to the profile up to 10 km. The model of Askne and Nordius gives the
 * wet delay at the ground from e0 when it gets their combination.
 */
struct WetDecay {
    double lapseKm {0.0};       ///< Decrease of temperature with height [K/m].
    double lambda  {0.0};       ///< From the profile of the vapour pressure.
    double gamma   {0.0};       ///< From the profile of the wet delay.
    double combined{0.0};       ///< 64.5 % of lambda and 35.5 % of gamma, for a station on the ground.
};

/// @brief Atmosphere over a place computed from a profile.
struct WeatherColumn {
    GpsTime  time;
    double   pressureHpa {0.0};         ///< At the place.
    double   temperatureK{0.0};
    double   vapourHpa   {0.0};
    double   meanTempK   {0.0};         ///< Weighted by water vapour, integrated.
    double   zhdM        {0.0};         ///< From the pressure at the place.
    double   zwdM        {0.0};         ///< Integrated.
    double   iwvKgM2     {0.0};         ///< Integrated.
    WetDecay decay;
    double   zwdModelM   {0.0};         ///< Model of Askne and Nordius with the combined decay.
};

/**
 * @brief Time series of profiles of a weather model (ERA5) at one place.
 *
 * CSV with a header and one row for every time and level: time (or valid_time,
 * UTC), pressure_level [hPa], geopotential z [m2/s2], temperature t [K] and
 * specific humidity q [kg/kg]. Other columns are not used.
 */
class WeatherProfile {
public:
    /// @throws IoException, ParseException, DataException
    explicit WeatherProfile(const std::filesystem::path& csv);

    [[nodiscard]] const std::vector<WeatherEpoch>& epochs() const { return m_epochs; }

private:
    std::vector<WeatherEpoch> m_epochs;
};

/**
 * @brief Geopotential height of a place [m].
 * @param latRad      Geodetic latitude [rad].
 * @param orthometricM Height above the sea level [m].
 */
double geopotentialHeight(double latRad, double orthometricM);

/// @brief Pressure at a height over the sea level, also under the lowest level [hPa].
double weatherPressure(const WeatherEpoch& epoch, double latRad, double orthometricM);

/**
 * @brief Delays and water vapour over a place.
 *
 * A place under the lowest level gets the temperature with the lapse rate of
 * the standard atmosphere and the specific humidity of this level.
 *
 * @param epoch        Profile of the place.
 * @param latRad       Geodetic latitude [rad].
 * @param ellipsoidalM Height over the ellipsoid [m].
 * @param geoidM       Height of the geoid over the ellipsoid [m].
 * @throws DataException when the place is over the top of the profile or far under it.
 */
WeatherColumn weatherColumn(const WeatherEpoch& epoch, double latRad, double ellipsoidalM, double geoidM);

/**
 * @brief Wet delay at the ground by Askne and Nordius (1987).
 * @param vapourHpa    Pressure of water vapour [hPa].
 * @param temperatureK Temperature [K].
 * @param lapseKm      Decrease of temperature with height [K/m].
 * @param decay        Decay parameter, lambda or the combination of Dousa and Elias.
 * @return ZWD [m].
 */
double askneNordiusZwd(double vapourHpa, double temperatureK, double lapseKm, double decay);

/// @brief Wet delay moved to another pressure by the parameter gamma (Dousa and Elias 2014).
double zwdAtPressure(double zwdM, double pressureHpa, double newPressureHpa, double gamma);

} // namespace loki::gnss
