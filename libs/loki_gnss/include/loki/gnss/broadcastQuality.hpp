#pragma once

#include <loki/gnss/clockQuality.hpp>
#include <loki/gnss/gnssTypes.hpp>

#include <Eigen/Dense>

#include <string>
#include <vector>

namespace loki::gnss {

/// @brief Broadcast orbit and clock minus the precise ones at one epoch.
struct BroadcastError {
    GpsTime         time;
    Eigen::Vector3d orbit{Eigen::Vector3d::Zero()};     ///< Up, along the flight, across it [m].
    double          clockM{0.0};                        ///< Without the common part of the constellation [m], NaN = unknown.
    double          rangeM{0.0};                        ///< Mean effect on a distance measured on the Earth [m], NaN = no clock.
};

/// @brief Findings about the messages of one satellite.
struct SatelliteBroadcastQuality {
    std::string                 satellite;
    GnssSystem                  system{GnssSystem::UNKNOWN};
    std::size_t                 nEpochs{0};         ///< Epochs with a precise position.
    std::size_t                 nWithoutMessage{0}; ///< No message, or only too old ones.
    std::size_t                 nUnhealthy{0};
    std::vector<BroadcastError> errors;
    Eigen::Vector3d             orbitRms{Eigen::Vector3d::Zero()};  ///< [m]
    double                      clockRmsM{0.0};     ///< NaN = no clocks.
    double                      rangeRmsM{0.0};     ///< NaN = nothing to compare.
    double                      worstRangeM{0.0};
};

/// @brief Findings about a NAV file.
struct BroadcastQualityResult {
    bool                                   antennas{false};     ///< Offsets of the antennas of satellites were used.
    std::vector<SatelliteBroadcastQuality> satellites;          ///< In the order of names.
};

/**
 * @brief Compares broadcast orbits and clocks (NAV) with the precise ones (SP3, CLK).
 *
 * A message gives the position of the antenna, SP3 the centre of mass: the offset is taken from
 * ANTEX (BeiDou: of the band B3I, checked with CODE orbits). Every constellation has its own time
 * in the messages, so the median of the clock differences of a constellation is removed at every
 * epoch, of BeiDou-2 and BeiDou-3 separately. The messages are used as by
 * KeplerOrbit, and only near their reference time.
 *
 * @param nav             Broadcast messages.
 * @param sp3             Precise orbits.
 * @param clocks          Precise clocks, may be empty.
 * @param antex           Calibration of antennas, nullptr = the offset stays in the differences.
 * @param constellations  Names as in gnss.constellations; others are left out.
 */
BroadcastQualityResult compareBroadcast(const NavFile& nav, const Sp3File& sp3, const SatelliteClocks& clocks,
                                        const AntexFile* antex, const std::vector<std::string>& constellations);

} // namespace loki::gnss
