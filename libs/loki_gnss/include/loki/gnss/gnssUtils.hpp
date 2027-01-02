#pragma once

#include <loki/gnss/gnssTypes.hpp>

#include <string>

namespace loki::gnss {

/// @brief One code observation chosen from those of a satellite.
struct ChosenCode {
    double      rangeM{0.0};    ///< Pseudorange [m], 0 when there is none.
    std::string code;           ///< RINEX 3 name, e.g. "C1C".
};

/**
 * @brief Selects the best available code observation of a satellite.
 *
 * The first frequency goes first: group delays in the messages belong to it.
 *
 * Priority order (per constellation):
 *   GPS / QZSS : C1C > C1W > C2W > C2C > C1X > C5X
 *   Galileo    : C1C > C1X > C5X > C7X > C8X
 *   GLONASS    : C1C > C1P > C2C > C2P
 *   BeiDou     : C2I > C6I > C7I > C1X > C5X
 *
 * @param sat     Satellite observation record.
 * @param system  GNSS constellation of the satellite.
 */
ChosenCode chooseCode(const SatObs& sat, GnssSystem system);

/// @brief Pseudorange of chooseCode() [m], 0 when there is none.
double selectPseudorange(const SatObs& sat, GnssSystem system);

/**
 * @brief Elevation-dependent observation weight: w = sin^2(elevation).
 *
 * @param elevRad  Elevation angle [rad].
 * @return         Weight in (0, 1].
 */
double elevationWeight(double elevRad);

/**
 * @brief Returns the inter-system bias map key for a constellation.
 *
 * GPS and QZSS share the GPS reference clock column and return "".
 * All other constellations return their name string used as ISB map key.
 *
 * @param system  GNSS constellation.
 * @return        ISB key string, or "" for GPS/QZSS.
 */
std::string isbKey(GnssSystem system);

/**
 * @brief GPS time of a calendar date and time given in the GPS time scale.
 *
 * RINEX 3 epochs of observations and of GPS and Galileo ephemerides are in
 * this scale, so no leap seconds are involved.
 *
 * @throws ParseException when the date does not exist.
 */
GpsTime gpsTimeFromCalendar(int year, int month, int day, int hour, int minute, double second);

/// @brief The time shifted by seconds, with the week kept consistent.
GpsTime shiftTime(const GpsTime& t, double seconds);

/// @brief GPS time minus UTC [s] at a time, from the table of leap seconds.
double gpsMinusUtc(const GpsTime& t);

} // namespace loki::gnss
