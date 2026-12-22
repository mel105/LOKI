#pragma once

#include <loki/gnss/gnssProductCatalog.hpp>
#include <loki/gnss/gnssTypes.hpp>

#include <vector>

namespace loki::gnss {

/**
 * @brief Joins several OBS files of one antenna into one time-ordered session.
 *
 * Files are ordered by their first epoch. Epochs that are not later than the
 * last accepted epoch (overlapping files) are dropped. Header data come from
 * the earliest file; a different antenna type or eccentricity in another file
 * is reported as a warning.
 *
 * @param parts  Parsed OBS files, in any order.
 * @return       Joined session.
 * @throws DataException when no file contains an epoch.
 */
ObsFile mergeObsFiles(std::vector<ObsFile> parts);

/// @brief Calendar days (GPS time) that contain at least one epoch.
std::vector<ProductDate> observedDays(const ObsFile& obs);

/// @brief Appends ephemerides of a following day.
void appendNav(NavFile& dst, const NavFile& src);

/// @brief Appends SP3 epochs later than the last epoch of dst.
void appendSp3(Sp3File& dst, const Sp3File& src);

/// @brief Appends clock records later than the last record of dst.
void appendClk(ClkFile& dst, const ClkFile& src);

} // namespace loki::gnss
