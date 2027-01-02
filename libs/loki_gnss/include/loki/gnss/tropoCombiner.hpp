#pragma once

#include <loki/gnss/gpt3.hpp>
#include <loki/gnss/troposphereFile.hpp>
#include <loki/gnss/weatherGrid.hpp>

#include <cstddef>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace loki::gnss {

/**
 * @brief How the wet delay of the stations and of the weather model are joined.
 *
 * A to E are the variants of Dousa et al. (2018). The weight of a source is 1 / sigma^2.
 * F is not in the article.
 */
enum class CombineVariant {
    GNSS,           ///< A: only stations, interpolated by kriging.
    GNSS_MORE,      ///< B: sigma 5 mm for the stations, 10 mm for the model.
    KRIGING,        ///< C: sigma of the stations from kriging, 10 mm for the model.
    EQUAL,          ///< D: the same weight.
    MODEL,          ///< E: only the weather model.
    DIFFERENCE      ///< F: the model plus the interpolated differences of the stations from it.
};

/// @brief All variants in the order of their letters.
inline const std::vector<CombineVariant> COMBINE_VARIANTS{CombineVariant::GNSS,    CombineVariant::GNSS_MORE,
                                                          CombineVariant::KRIGING, CombineVariant::EQUAL,
                                                          CombineVariant::MODEL,   CombineVariant::DIFFERENCE};

/// @brief Letter A to F. @throws ConfigException for another text.
CombineVariant combineVariantFromString(const std::string& letter);

/// @brief Letter of a variant.
char combineVariantLetter(CombineVariant variant);

/// @brief Short description of a variant.
std::string combineVariantName(CombineVariant variant);

/// @brief Weather model over one place at all its times.
struct PlaceWeather {
    double              latDeg   {0.0}, lonDeg{0.0};
    double              seaLevelM{0.0};             ///< Height of the place over the sea level.
    struct Step {
        double timeS    {0.0};                      ///< GPS time [s].
        double zhdM     {0.0}, zwdM{0.0};
        double seaFactor{1.0};                      ///< Wet delay at the sea level / at the place.
        double meanTempK{0.0};
    };
    std::vector<Step>   steps;

    /// @brief State interpolated in time. @throws DataException outside of the model.
    [[nodiscard]] Step at(const GpsTime& time) const;
};

/// @brief Delay at one place and time.
struct CombinedDelay {
    double zhdM      {0.0};
    double zwdM      {0.0};
    double sigmaZwdM {0.0};     ///< From kriging; NaN for the variant MODEL.
    double zwdModelM {0.0};     ///< Wet delay of the weather model.
    double iwvKgM2   {0.0};

    [[nodiscard]] double ztdM() const { return zhdM + zwdM; }
    [[nodiscard]] double ztdModelM() const { return zhdM + zwdModelM; }
};

/// @brief Station used for the combination.
struct CombineStation {
    std::string         name;
    PlaceWeather        weather;
    std::size_t         place{0};   ///< Number of its place, near stations have the same one.
    std::vector<double> ztdM;       ///< For every time; NaN = no value.
    bool                used{true}; ///< False = it disagrees with its surroundings and was left out.
};

/// @brief Value [m] for every station and time.
using StationDelays = std::vector<std::vector<double>>;

/// @brief Error of the combination at stations that did not take part in it.
struct CombineCheck {
    std::string    group;           ///< "one place", "a third" or "a half".
    CombineVariant variant{CombineVariant::GNSS};
    std::size_t    count {0};
    double         meanM {0.0};     ///< Combination minus GNSS.
    double         stdM  {0.0};
    double         rmsM  {0.0};
};

/**
 * @brief Gives a height over the sea level to stations that have none or a wrong one.
 *
 * Official files have a few stations with a mistake of tens of metres. Where the geoid
 * differs from GPT3 by more than 10 m, the height is computed with the geoid of GPT3.
 * @return Names of the changed stations.
 */
std::vector<std::string> correctSeaLevels(std::vector<TropoStation>& stations, const Gpt3& gpt3);

/**
 * @brief Zenith delays from a network of GNSS stations and a weather model (Dousa et al. 2018).
 *
 * The hydrostatic delay comes from the model. What is left of the delay at a
 * station is the wet delay; it is moved to the sea level by the parameter gamma
 * of the model, interpolated by simple kriging with the mean of the stations and
 * moved to the height of the place. The variogram is common for all times. Stations
 * with a mean difference from their surroundings over 10 mm and over 4 sigma of the
 * others are left out, one by one from the worst.
 */
class TropoCombiner {
public:
    /**
     * @brief Prepares the stations.
     * @param stations Network; stations outside of the model or without the height over the sea level are left out.
     * @param model    Weather model; it must live as long as this object.
     * @param first    First time of the result.
     * @param last     Time after the last one.
     * @throws DataException for less than 5 stations or when the times do not meet.
     */
    TropoCombiner(const std::vector<TropoStation>& stations, const WeatherGrid& model, const GpsTime& first,
                  const GpsTime& last);
    ~TropoCombiner();
    TropoCombiner(TropoCombiner&&) noexcept;
    TropoCombiner& operator=(TropoCombiner&&) noexcept;

    [[nodiscard]] const std::vector<GpsTime>& times() const;
    [[nodiscard]] const std::vector<CombineStation>& stations() const;

    /// @brief Weather of the model at a place, needed by at(). @throws DataException outside of the model.
    [[nodiscard]] PlaceWeather weather(double latDeg, double lonDeg, double seaLevelM) const;

    /// @brief Delay at a place from all stations at times()[time].
    [[nodiscard]] CombinedDelay at(const PlaceWeather& place, std::size_t time, CombineVariant variant) const;

    /**
     * @brief Delay at every station computed without it and its neighbours.
     * @param groups The places are split to this many groups and each is computed from the others;
     *               0 = every place alone. Stations closer than 10 km are one place.
     * @return For every variant ZTD at every station and time, for unused stations from all the others; NaN where there is no result.
     */
    [[nodiscard]] std::vector<StationDelays> withoutStations(int groups, const std::vector<CombineVariant>& variants) const;

    /// @brief Errors of all variants over the used stations and all times.
    [[nodiscard]] std::vector<CombineCheck> check(int groups) const;

    /// @brief Distance over which the wet delays are related [km] (range of the variogram).
    [[nodiscard]] double rangeKm(CombineVariant variant) const;

private:
    void _leaveOutWrong();

    struct Impl;
    std::unique_ptr<Impl> m_impl;
};

} // namespace loki::gnss
