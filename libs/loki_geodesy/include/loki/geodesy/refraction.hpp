#pragma once

namespace loki::geodesy {

/// @brief Air at the observer.
struct Atmosphere {
    double pressureHpa{0.0};        ///< 0 = standard pressure at the height of the observer.
    double temperatureC{10.0};
    double humidity{0.5};           ///< Relative, in [0, 1].
};

/// @brief Standard pressure at a height above sea level [hPa], ISO 2533.
[[nodiscard]] double standardPressure(double heightM);

/**
 * @brief Refraction of light: how much the air lifts an object above its true direction [rad].
 *
 * Integral over a layered atmosphere with a constant fall of the temperature of 6.5 K/km up to
 * 11 km and a constant temperature above it (Auer and Standish 1979, Hohenkerk and Sinclair
 * 1985), for visible light of 0.574 micrometres.
 *
 * @param apparentElevation Elevation as seen by the observer [rad], from -3 to 90 degrees.
 * @param air               Air at the observer.
 * @param latitude          [rad], for the gravity.
 * @param heightM           Height of the observer [m].
 * @throws DataException for an elevation below -3 degrees.
 */
[[nodiscard]] double refraction(double apparentElevation, const Atmosphere& air, double latitude,
                                double heightM);

/**
 * @brief Elevation seen by the observer from the true one [rad].
 * @return NaN when the object is so low that it cannot be seen even with the refraction.
 */
[[nodiscard]] double apparentElevation(double trueElevation, const Atmosphere& air, double latitude,
                                       double heightM);

} // namespace loki::geodesy
