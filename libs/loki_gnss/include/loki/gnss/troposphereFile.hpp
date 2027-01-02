#pragma once

#include <loki/gnss/gnssTypes.hpp>

#include <filesystem>
#include <limits>
#include <string>
#include <vector>

namespace loki::gnss {

/// @brief One epoch of a station in a SINEX_TRO file; NaN = not in the file.
struct TropoReferenceEpoch {
    GpsTime time;
    double  ztdM          {std::numeric_limits<double>::quiet_NaN()};
    double  gradientNorthM{std::numeric_limits<double>::quiet_NaN()};
    double  gradientEastM {std::numeric_limits<double>::quiet_NaN()};
    double  iwvKgM2       {std::numeric_limits<double>::quiet_NaN()};
    double  meanTempK     {std::numeric_limits<double>::quiet_NaN()};
};

/// @brief Troposphere of one station from a SINEX_TRO file.
struct TropoReference {
    std::string                      solution;  ///< E.g. "EUR0OPSFIN".
    std::string                      file;
    std::string                      station;   ///< Name in the file, empty when it is not there.
    std::vector<TropoReferenceEpoch> epochs;    ///< In the order of time.

    /// @brief Values interpolated between two epochs at most maxGapS apart; NaN elsewhere.
    [[nodiscard]] TropoReferenceEpoch at(const GpsTime& time, double maxGapS) const;
};

/**
 * @brief Reads a troposphere file SINEX_TRO (versions 0.01, 1.00 and 2.00, also .gz).
 *
 * @param file      File of an analysis centre.
 * @param stations  Possible names of the station; the first four letters decide.
 * @throws IoException, ParseException
 */
TropoReference readTropoReference(const std::filesystem::path& file, const std::vector<std::string>& stations);

/// @brief Station of a network with its zenith delays.
struct TropoStation {
    std::string                      name;
    double                           latDeg   {0.0}, lonDeg{0.0};
    double                           heightM  {0.0};                                        ///< Over the ellipsoid.
    double                           seaLevelM{std::numeric_limits<double>::quiet_NaN()};   ///< Over the sea level; NaN = not in the file.
    std::vector<TropoReferenceEpoch> epochs;                                                ///< In the order of time.
};

/**
 * @brief Reads all stations of a troposphere file with their positions (SINEX_TRO 2.00, also .gz).
 * @throws IoException, ParseException
 */
std::vector<TropoStation> readTropoNetwork(const std::filesystem::path& file);

} // namespace loki::gnss
