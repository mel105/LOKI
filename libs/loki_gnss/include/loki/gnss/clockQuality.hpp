#pragma once

#include <loki/gnss/gnssTypes.hpp>
#include <loki/gnss/orbitQuality.hpp>

#include <map>
#include <string>
#include <utility>
#include <vector>

namespace loki::gnss {

/// @brief Clock of one satellite: times in GPS seconds from 1980 and errors of the clock [s].
using ClockSeries = std::vector<std::pair<double, double>>;

/// @brief Clocks of satellites by their names.
using SatelliteClocks = std::map<std::string, ClockSeries>;

/// @brief Satellite clocks of a CLK file in the order of time, without repeated epochs.
SatelliteClocks clocksOf(const ClkFile& clk);

/// @brief Satellite clocks of an SP3 file.
SatelliteClocks clocksOf(const Sp3File& sp3);

/// @brief Clock that jumped.
struct ClockStep {
    GpsTime time;               ///< First epoch after the jump, or the wrong epoch.
    double  nanoseconds{0.0};
    bool    single{false};      ///< One wrong value, the clock goes on as before it.
};

/// @brief Findings about the clock of one satellite.
struct SatelliteClockQuality {
    std::string             satellite;
    GnssSystem              system{GnssSystem::UNKNOWN};
    std::size_t             nValues{0};
    std::vector<ProductGap> gaps;               ///< Epochs of the file without this satellite.
    std::vector<ClockStep>  steps;
    double                  offsetUs{0.0};      ///< Error of the clock in the middle of the data [us].
    double                  driftNsPerDay{0.0};
    double                  noiseNs{0.0};       ///< Change that the last two epochs do not predict, as white noise [ns].
    /// Clock without its line: GPS seconds and nanoseconds, every CURVE_STEP_S.
    std::vector<std::pair<double, double>> curve;
};

/// @brief Findings about clocks of satellites.
struct ClockQualityResult {
    double                             intervalS{0.0};
    GpsTime                            first, last;
    std::size_t                        nEpochs{0};
    std::size_t                        nExpectedEpochs{0};
    std::vector<ProductGap>            gaps;            ///< Of the whole file.
    std::vector<ClockStep>             commonSteps;     ///< Jumps of all clocks together = of the reference clock.
    std::vector<SatelliteClockQuality> satellites;      ///< In the order of names.
};

/**
 * @brief Quality of precise clocks (CLK, or the clocks in SP3).
 *
 * Changes common to all satellites belong to the reference clock and are removed first. A jump
 * is then a difference of two lines, fitted before and after an epoch.
 */
class ClockQuality {
public:
    /// Step of SatelliteClockQuality::curve [s].
    static constexpr double CURVE_STEP_S = 600.0;

    /**
     * @param jumpNs          Smallest jump that is found [ns].
     * @param constellations  Names as in gnss.constellations; others are left out.
     */
    ClockQuality(double jumpNs, std::vector<std::string> constellations);

    /// @throws DataException if there are less than two epochs.
    [[nodiscard]] ClockQualityResult analyze(const SatelliteClocks& clocks) const;

private:
    double                   m_jumpNs;
    std::vector<std::string> m_constellations;
};

/// @brief Comparison of two products of clocks.
struct ClockAgreement {
    std::size_t nCompared{0};
    double      rmsNs{0.0};             ///< Middle one of the satellites, without the difference common to a constellation.
    std::string worstSatellite;
    double      worstNs{0.0};           ///< RMS of the worst satellite.
};

/// @brief Compares two products at their common epochs, e.g. the clocks of a CLK and an SP3 file.
ClockAgreement compareClocks(const SatelliteClocks& a, const SatelliteClocks& b);

} // namespace loki::gnss
