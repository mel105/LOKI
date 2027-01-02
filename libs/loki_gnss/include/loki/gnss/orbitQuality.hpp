#pragma once

#include <loki/geodesy/orbitElements.hpp>
#include <loki/gnss/gnssTypes.hpp>

#include <Eigen/Dense>

#include <string>
#include <vector>

namespace loki::gnss {

/// @brief Interval without data between two epochs.
struct ProductGap {
    GpsTime     start;              ///< Last epoch before.
    GpsTime     end;                ///< First epoch after.
    std::size_t missingEpochs{0};
};

/// @brief Position of a satellite compared with the computed orbit.
struct OrbitPoint {
    GpsTime                 time;
    /// Position in the file minus the computed one: up, along the flight, across it [m].
    Eigen::Vector3d         difference{Eigen::Vector3d::Zero()};
    geodesy::OrbitElements  elements;       ///< Of the computed orbit, in the system GCRS.
};

/// @brief Position that does not fit the positions before and after it.
struct WrongPosition {
    GpsTime time;
    double  errorM{0.0};
};

/// @brief Findings about one satellite of an SP3 file.
struct SatelliteOrbitQuality {
    std::string                satellite;
    GnssSystem                 system{GnssSystem::UNKNOWN};
    std::size_t                nPositions{0};
    std::vector<ProductGap>    gaps;            ///< Epochs of the file without this satellite.
    std::size_t                nPredicted{0};   ///< Positions marked as predicted.
    std::size_t                nManeuvers{0};   ///< Positions marked as a manoeuvre.
    std::vector<WrongPosition> wrong;
    std::vector<OrbitPoint>    points;          ///< Without the wrong ones; empty if no orbit was computed.
    std::string                failure;         ///< Why no orbit was computed.
    Eigen::Vector3d            rms{Eigen::Vector3d::Zero()};    ///< Up, along, across [m].
    double                     sunlight{0.0};   ///< Estimated pressure of the sunlight of the first day [m^2/kg].

    /// @brief RMS of the distance from the computed orbit [m], NaN without an orbit.
    [[nodiscard]] double rmsM() const;
};

/// @brief Findings about an SP3 file.
struct OrbitQualityResult {
    double                             intervalS{0.0};
    std::vector<GpsTime>               epochs;
    std::size_t                        nExpectedEpochs{0};
    std::vector<ProductGap>            gaps;                    ///< Of the whole file.
    std::size_t                        nDisorderedEpochs{0};    ///< Repeated or older than the previous one.
    std::vector<SatelliteOrbitQuality> satellites;              ///< In the order of names.
};

/**
 * @brief Quality of precise orbits (SP3).
 *
 * Every satellite gets its own orbit for every day: gravity field, Sun, Moon and the pressure
 * of the sunlight, determined from the positions by least squares (geodesy::fitOrbit()). Good
 * positions stay within about 1 m of it. Single wrong positions are found against their
 * neighbours and are not used for the orbit.
 */
class OrbitQuality {
public:
    /**
     * @param wrongPositionM  Smallest error of a single position that is found [m].
     * @param constellations  Names as in gnss.constellations; others are left out.
     */
    OrbitQuality(double wrongPositionM, std::vector<std::string> constellations);

    /// @brief Checks the file.
    /// @throws DataException if the file has less than two epochs.
    [[nodiscard]] OrbitQualityResult analyze(const Sp3File& sp3) const;

private:
    double                   m_wrongPositionM;
    std::vector<std::string> m_constellations;
};

} // namespace loki::gnss
