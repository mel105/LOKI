#pragma once

#include <loki/gnss/gnssSession.hpp>
#include <loki/gnss/gpt3.hpp>
#include <loki/gnss/meteoSeries.hpp>
#include <loki/gnss/tropoConfig.hpp>
#include <loki/gnss/troposphereFile.hpp>
#include <loki/gnss/weatherProfile.hpp>

#include <Eigen/Dense>

#include <limits>
#include <optional>
#include <string>
#include <vector>

namespace loki::gnss {

/// @brief Mean troposphere of one interval; NaN = not known.
struct TropoInterval {
    GpsTime     time;                       ///< Middle of the interval.
    std::size_t nEpochs{0};
    double      meanSatellites{0.0};
    double      ztdM{0.0};                  ///< Total zenith delay.
    double      sigmaZtdM{0.0};             ///< Formal.
    double      scatterM{0.0};              ///< Standard deviation of the epochs in the interval.
    Eigen::Vector2d gradientM{Eigen::Vector2d::Zero()};         ///< To the north and east.
    Eigen::Vector2d sigmaGradientM{Eigen::Vector2d::Zero()};
    double      pressureHpa {std::numeric_limits<double>::quiet_NaN()};     ///< At the antenna.
    double      temperatureK{std::numeric_limits<double>::quiet_NaN()};
    double      meanTempK   {std::numeric_limits<double>::quiet_NaN()};
    double      zhdM        {std::numeric_limits<double>::quiet_NaN()};     ///< Hydrostatic part, from the pressure.
    double      zwdM        {std::numeric_limits<double>::quiet_NaN()};     ///< Wet part, the rest.
    double      iwvKgM2     {std::numeric_limits<double>::quiet_NaN()};     ///< Water vapour over the station.
};

/// @brief Differences of one quantity: this program minus the official solution.
struct TropoAgreement {
    std::size_t n{0};
    double      mean{0.0}, std{0.0}, largest{0.0};
};

/// @brief Comparison with one official solution.
struct TropoComparison {
    TropoReference                   reference;
    std::vector<TropoReferenceEpoch> differences;      ///< Of the intervals that have a reference.
    TropoAgreement                   ztdM, gradientNorthM, gradientEastM, iwvKgM2;
};

/// @brief Weather model over the station at one time and the delay from GNSS around it.
struct TropoWeather {
    WeatherColumn model;
    double        ztdM   {std::numeric_limits<double>::quiet_NaN()};    ///< From GNSS, mean around the time.
    double        iwvKgM2{std::numeric_limits<double>::quiet_NaN()};    ///< From GNSS with the pressure used.

    [[nodiscard]] double modelZtdM() const { return model.zhdM + model.zwdM; }
};

/// @brief Everything computed by loki_tropo.
struct TropoFindings {
    std::vector<PppResult>       epochs;
    std::vector<TropoInterval>   intervals;
    std::vector<TropoComparison> comparisons;
    std::vector<TropoWeather>    weather;           ///< In the span of the observations.
    TropoAgreement               weatherZtdM;       ///< GNSS minus the weather model.
    TropoAgreement               weatherIwvKgM2;
    TropoAgreement               wetModelM;         ///< Model of Dousa and Elias minus the integral.
    double                       geoidM{0.0};       ///< Used for the heights of the weather model.
    Eigen::Vector3d              markerEcefM{Eigen::Vector3d::Zero()};
    double                       latitudeRad{0.0}, longitudeRad{0.0}, heightM{0.0};
    std::optional<Gpt3Values>    usual;             ///< Model GPT3 on this day, without the grid nothing.
    double                       priorPressureHpa{0.0};     ///< Used in PPP.
    std::string                  pressureSource;            ///< Of priorPressureHpa.
    std::string                  meanTemperatureSource;
};

/// @brief Files for the computation.
struct TropoInputs {
    const ObsFile*              obs{nullptr};
    PreciseProducts             products;
    std::optional<MeteoSeries>  meteo;              ///< Pressure at the antenna or near it.
    std::optional<WeatherProfile> era5;             ///< Gives the pressure when there is no meteo.
    std::vector<TropoReference> references;
};

/**
 * @brief Means of epochs over intervals counted from midnight of GPS time.
 *
 * An interval with data on less than half of its length is left out.
 *
 * @param epochs       Results of PPP.
 * @param epochStepS   Interval of the observations [s].
 * @param intervalMin  Length of an interval [min].
 */
std::vector<TropoInterval> meanTroposphere(const std::vector<PppResult>& epochs, double epochStepS,
                                           double intervalMin);

/// @brief Compares the intervals with an official solution interpolated to their middles.
TropoComparison compareTroposphere(const std::vector<TropoInterval>& intervals, TropoReference reference);

/**
 * @brief Troposphere over a fixed station: zenith delay and gradients by PPP,
 *        with the actual pressure also the wet delay and the water vapour.
 */
class TropoAnalyzer {
public:
    explicit TropoAnalyzer(const TropoAppConfig& cfg);

    /**
     * @brief Computes the troposphere, writes the protocol and the CSV files.
     * @throws DataException when the observations or products are not usable.
     */
    TropoFindings run(TropoInputs in) const;

private:
    /// Atmosphere over the place at all times of the weather model.
    std::vector<WeatherColumn> _columns(const WeatherProfile& era5, double latRad, double heightM,
                                        const TropoFindings& f) const;
    void _addWater(TropoFindings& f, const MeteoSeries& meteo, double riseM, const MeteoSeries* era5) const;
    void _compareWeather(TropoFindings& f, const std::vector<WeatherColumn>& columns, const MeteoSeries& meteo,
                         double riseM) const;
    void _writeProtocol(const TropoInputs& in, const TropoFindings& f) const;
    void _writeTables(const TropoFindings& f) const;

    TropoAppConfig m_cfg;
};

} // namespace loki::gnss
