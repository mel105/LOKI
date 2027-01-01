#pragma once

#include <loki/gnss/gnssQcConfig.hpp>
#include <loki/gnss/gnssTypes.hpp>

#include <array>
#include <cstddef>
#include <limits>
#include <map>
#include <string>
#include <vector>

namespace loki::gnss {

/**
 * @brief Why the carrier phase of a satellite was interrupted.
 */
enum class InterruptionKind {
    GAP,        ///< The satellite was not recorded although the receiver worked.
    REPORTED,   ///< Loss of lock reported by the receiver (RINEX LLI).
    SLIP        ///< Jump found by comparing two frequencies.
};

/// @brief Name of the kind as written to the CSV file.
std::string interruptionName(InterruptionKind kind);

/**
 * @brief One interruption of the phase of one satellite.
 */
struct Interruption {
    GpsTime          time;                ///< First epoch after the interruption.
    std::string      satellite;
    InterruptionKind kind{InterruptionKind::GAP};
    double           durationS{0.0};      ///< Time without data, 0 for a slip.
    double           elevationDeg{std::numeric_limits<double>::quiet_NaN()};
};

/**
 * @brief Time when the receiver recorded nothing.
 */
struct FileGap {
    GpsTime     start;                    ///< Last epoch before the gap.
    GpsTime     end;                      ///< First epoch after it.
    std::size_t missingEpochs{0};
};

/**
 * @brief Jump of the clock of the receiver.
 */
struct ClockJump {
    GpsTime time;
    double  milliseconds{0.0};
    bool    codeOnly{false};              ///< The phase did not jump, so it does not fit the code any more.
};

/**
 * @brief Continuous recording of one satellite.
 */
struct TrackedArc {
    std::string satellite;
    GpsTime     start;
    GpsTime     end;
};

/**
 * @brief One satellite over the elevation mask, recorded or not.
 */
struct VisibleArc {
    std::string satellite;
    GpsTime     start;
    GpsTime     end;
};

/**
 * @brief Counts and sums of a signal in a part of the sky.
 */
struct SignalCell {
    std::size_t nMultipath{0};
    double      sumMultipath2{0.0};       ///< [m^2]
    std::size_t nStrength{0};
    double      sumStrength{0.0};         ///< [dB-Hz]

    /// @brief RMS of multipath and noise [m], NaN without data.
    [[nodiscard]] double multipath() const;
    /// @brief Mean signal strength [dB-Hz], NaN without data.
    [[nodiscard]] double strength() const;
    /// @brief Adds another cell.
    void add(const SignalCell& other);
};

/**
 * @brief Quality of one signal, e.g. Galileo 5Q.
 */
struct SignalQuality {
    static constexpr int ELEVATION_BINS = 18;       ///< By 5 deg.
    static constexpr int AZIMUTH_BINS   = 36;       ///< By 10 deg.

    GnssSystem  system{GnssSystem::UNKNOWN};
    std::string name;                     ///< Band and tracking mode, e.g. "1C".
    std::size_t nExpected{0};             ///< Epochs of its satellites over the mask.
    std::size_t nCode{0};                 ///< Recorded pseudoranges over the mask.
    std::size_t nPhase{0};                ///< Recorded phases over the mask.
    SignalCell  overMask;                 ///< All data over the mask.
    SignalCell  high;                     ///< Data over HIGH_ELEVATION_DEG.
    /// Cells of the sky: [elevation bin * AZIMUTH_BINS + azimuth bin].
    std::vector<SignalCell> sky = std::vector<SignalCell>(
        static_cast<std::size_t>(ELEVATION_BINS) * AZIMUTH_BINS);

    /// @brief All azimuths of one elevation bin together.
    [[nodiscard]] SignalCell ring(int elevationBin) const;
};

/**
 * @brief Data of one constellation.
 */
struct SystemQuality {
    GnssSystem  system{GnssSystem::UNKNOWN};
    std::size_t nSatellites{0};           ///< Recorded at least once.
    std::size_t nExpected{0};             ///< Epochs of recorded satellites over the mask.
    std::size_t nObserved{0};             ///< ... with any observation.
    std::size_t nComplete{0};             ///< ... with code and phase on two frequencies, see singleFrequency.
    std::size_t nInterruptions{0};        ///< Interruptions over the mask.
    std::string worstSatellite;           ///< The one with the most interruptions over the mask.
    std::size_t nWorstInterruptions{0};
    /// Satellites that never gave two frequencies, e.g. a failed transmitter; one is complete for them.
    std::vector<std::string> singleFrequency;
    std::vector<std::string> neverTracked;///< Healthy satellites that were visible but not recorded.
};

/**
 * @brief State of one epoch.
 */
struct EpochQuality {
    GpsTime                       time;
    std::map<GnssSystem, int>     satellites;   ///< Recorded satellites by constellation.
    double                        clockS{std::numeric_limits<double>::quiet_NaN()};
};

/**
 * @brief Everything ObsQuality finds in an OBS file.
 */
struct ObsQualityResult {
    bool                  hasElevations{false};     ///< The NAV file and the position were available.
    double                intervalS{0.0};           ///< Most frequent step of the epochs.
    std::size_t           nEpochs{0};
    std::size_t           nExpectedEpochs{0};       ///< From the first to the last one.
    std::size_t           nDisorderedEpochs{0};     ///< Repeated, or older than the previous one.
    bool                  hasPosition{false};       ///< The position below was computed from the codes.
    std::array<double, 3> position{};               ///< [m], ECEF, median of some epochs
    double                headerDistanceM{std::numeric_limits<double>::quiet_NaN()};
    std::vector<FileGap>        gaps;
    std::vector<ClockJump>      clockJumps;
    std::vector<Interruption>   interruptions;      ///< In time order.
    std::vector<TrackedArc>     tracked;
    std::vector<VisibleArc>     visible;
    std::vector<SignalQuality>  signals;            ///< By constellation and name.
    std::vector<SystemQuality>  systems;
    std::vector<EpochQuality>   epochs;
};

/**
 * @brief Checks the observations of one receiver.
 *
 * - Completeness: recorded epochs against the sampling interval, recorded
 *   satellites against those over the elevation mask by the NAV file.
 * - Interruptions of the carrier phase: gaps, the loss-of-lock indicator, and
 *   slips from the geometry-free and Melbourne-Wuebbena combinations.
 * - Clock of the receiver: jumps by the median over all satellites.
 * - Multipath and noise of each code: code minus phases of two frequencies,
 *   reduced by the mean of every arc without interruption.
 * - Signal strength.
 *
 * Without a NAV file the elevations are unknown: everything recorded is used
 * and the expected number of observations is not computed.
 */
class ObsQuality {
public:
    /// Signals are rated by their strength over this elevation.
    static constexpr double HIGH_ELEVATION_DEG = 50.0;

    /**
     * @param cfg          Detection limits.
     * @param systems      Constellations to check, names as in gnss.constellations.
     * @param elevMaskDeg  Elevation mask [deg].
     */
    ObsQuality(GnssQcConfig cfg, std::vector<std::string> systems, double elevMaskDeg);

    /**
     * @brief Checks the observations.
     * @param obs  Observations; epochs in any order.
     * @param nav  Broadcast ephemerides, or nullptr.
     * @throws DataException when there are fewer than two epochs.
     */
    [[nodiscard]] ObsQualityResult analyze(const ObsFile& obs, const NavFile* nav) const;

private:
    GnssQcConfig             m_cfg;
    std::vector<std::string> m_systems;
    double                   m_elevMaskDeg;
};

} // namespace loki::gnss
