#pragma once

#include <loki/gnss/gnssTypes.hpp>

#include <string>

namespace loki::gnss {

/// @brief RINEX letter of a constellation, '?' when unknown.
char systemLetter(GnssSystem system);

/// @brief Name of a constellation as in gnss.constellations, e.g. "GALILEO".
std::string systemConfigName(GnssSystem system);

/// @brief RINEX name of a satellite, e.g. "G05".
std::string satelliteName(GnssSystem system, int prn);

/**
 * @brief Carrier frequency of a RINEX 3 band [Hz].
 *
 * @param system   Constellation.
 * @param band     Second character of an observation code, e.g. '5' of "C5Q".
 * @param channel  Frequency channel of a GLONASS satellite, for bands 1 and 2.
 * @return         0 when the constellation has no such band.
 */
double bandFrequency(GnssSystem system, char band, int channel = 0);

} // namespace loki::gnss
