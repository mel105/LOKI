#pragma once

#include <loki/gnss/gnssTypes.hpp>

#include <string>
#include <vector>

namespace loki::gnss {

/**
 * @brief Reads global maps of the ionosphere in the IONEX 1.0 or 1.1 format, also compressed by gzip.
 *
 * Values that are not available are NaN. Biases of receivers are read from
 * the header when they are there.
 *
 * @throws FileNotFoundException when the file does not exist.
 * @throws ParseException when it is not IONEX with maps of one layer.
 */
IonexFile readIonex(const std::string& path);

/**
 * @brief Adds the maps of the following day; a map of the same time is kept once.
 * @throws DataException when the two files have different grids.
 */
void appendIonex(IonexFile& file, const IonexFile& next);

/**
 * @brief Vertical TEC of the maps at a place and time [TECU].
 *
 * The two nearest maps are turned with the Sun to the time, as the IONEX
 * format recommends, and values between the points of the grid are bilinear.
 *
 * @param file    Maps in time order.
 * @param t       Time.
 * @param latDeg  Geocentric latitude [deg].
 * @param lonDeg  Longitude [deg].
 * @return        NaN outside the time of the maps or where a value is missing.
 */
double ionexVtec(const IonexFile& file, const GpsTime& t, double latDeg, double lonDeg);

/**
 * @brief Writes maps in the IONEX 1.0 format, TEC with one decimal.
 * @param file     Maps of one grid in time order, latitudes from the north; NaN is written as not available.
 * @param path     File to write.
 * @param comment  Lines of the description in the header, each at most 60 characters.
 * @throws IoException when the file cannot be written.
 * @throws DataException without maps or for maps that are not regular.
 */
void writeIonex(const IonexFile& file, const std::string& path, const std::vector<std::string>& comment);

} // namespace loki::gnss
