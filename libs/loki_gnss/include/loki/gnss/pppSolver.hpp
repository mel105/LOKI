#pragma once

#include <loki/gnss/gnssTypes.hpp>
#include <loki/gnss/sp3Orbit.hpp>
#include <loki/gnss/pppFilter.hpp>
#include <loki/gnss/phaseWindup.hpp>
#include <loki/gnss/correctionModel.hpp>
#include <loki/gnss/obsBiasParser.hpp>
#include <loki/gnss/gnssConfig.hpp>

#include <Eigen/Dense>

#include <array>
#include <map>
#include <memory>
#include <vector>

namespace loki::gnss {

// =============================================================================
//  PppResult
// =============================================================================

struct PppResult {
    GpsTime time;

    // Marker position [m] ECEF (antenna eccentricity from the OBS header removed).
    double  x{0.0}, y{0.0}, z{0.0};

    // Formal position sigmas [m] from Kalman covariance diagonal.
    double  sigmaXm{0.0}, sigmaYm{0.0}, sigmaZm{0.0};

    // Receiver clock [m].
    double  clkBiasM{0.0};
    double  sigmaClkM{0.0};

    // Troposphere [m].
    double  ztdWetM{0.0};
    double  ztdTotalM{0.0};
    double  sigmaZtdM{0.0};

    // Gradients of the troposphere to the north and east [m], zero when not estimated.
    Eigen::Vector2d gradientM{Eigen::Vector2d::Zero()};
    Eigen::Vector2d sigmaGradientM{Eigen::Vector2d::Zero()};

    double  isbGalM{0.0};
    double  pdop{0.0};
    int     nSats{0};
    bool    valid{false};
    bool    converged{false};

    // Full ECEF position covariance [m^2].
    Eigen::Matrix3d posCov{Eigen::Matrix3d::Zero()};

    // Kinematic mode: velocity in the local East-North-Up frame [m/s] and
    // its formal 3D sigma [m/s].
    bool    hasVelocity{false};
    double  velE{0.0}, velN{0.0}, velU{0.0};
    double  sigmaVelMs{0.0};

    // Kinematic forward + backward run: 3D difference of the two positions
    // [m], negative when only one run solved the epoch.
    double  fwdBwdDiffM{-1.0};
    bool    bothConverged{false};

    // Per-satellite post-fit residuals for this epoch.
    std::vector<PppSatResidual> satResiduals;
};

// =============================================================================
//  PppSolverConfig
// =============================================================================

struct PppSolverConfig {
    std::vector<std::string> constellations{"GPS"};
    double elevMaskDeg{10.0};
    bool   phaseWindup{true};
    bool   pcoPcv{false};
    bool   solidTides{false};  ///< IERS 2010 step-1 solid Earth tide (Moon + Sun).
    bool   applyOsb{true};

    bool   kinematic{false};     ///< Moving antenna: position estimated per epoch.
    bool   combined{true};       ///< Kinematic: combine forward and backward runs.
    double maxGapS{5.0};         ///< Kinematic: longer data gap restarts position and ambiguities [s].

    /// Static: the position of the whole session is found first and held, then a forward and a
    /// backward run are combined. Every epoch then knows all data, for the troposphere.
    bool   smoothed{false};
    /// Mean pressure at the antenna [hPa] for the hydrostatic delay, 0 = standard atmosphere.
    double pressureHpa{0.0};

    PppFilterConfig filter{};

    explicit PppSolverConfig() = default;
};

// =============================================================================
//  PppSolver
// =============================================================================

/**
 * @brief Precise Point Positioning solver (ionosphere-free combination).
 *
 * Corrections applied per observation:
 *   - Satellite clock from RINEX CLK (AS records, O(log n) lookup).
 *   - Ionosphere-free combination eliminates first-order iono.
 *   - Troposphere: ZHD fixed (Saastamoinen + NMF); ZWD estimated by filter.
 *   - Satellite PCO: SP3 orbits are to Centre of Mass (CoM); CLK products
 *     are generated consistent with the Antenna Phase Centre (APC).
 *   - Receiver antenna height offset (antDeltaH from OBS header) applied
 *     to translate from marker to ARP before processing.
 *   - Phase windup (carrier phase only, lambda = c/(f1+f2)).
 *   - OSB code bias alignment to CLK reference signals.
 */
class PppSolver {
public:
    using Config = PppSolverConfig;

    explicit PppSolver(Config                                         cfg,
                       std::shared_ptr<Sp3Orbit>                      orbit,
                       OsbFile                                        osb   = {},
                       AntexFile                                      antex = {},
                       std::vector<std::unique_ptr<CorrectionModel>>  corrections = {});

    [[nodiscard]] std::vector<PppResult> solveAll(
        const ObsFile&    obs,
        const NavFile&    nav,
        const GnssConfig& gnssCfg) const;

private:
    /// Troposphere, antenna and epoch-independent inputs of one session.
    struct SessionContext {
        double              zhdZen{0.0};       ///< Zenith hydrostatic delay [m].
        double              latRad{0.0};
        double              hM{0.0};
        int                 doy{1};
        const AntennaCalib* rcvAnt{nullptr};
    };

    /// Code-only position fix used to start the kinematic filter.
    struct CodeFix {
        bool   valid{false};
        double x{0.0}, y{0.0}, z{0.0};
        double clkM{0.0};
    };

    /**
     * @brief Builds corrected IF observations of one epoch for receiver
     *        position rcv.
     *
     * @param windup  Phase windup accumulator; nullptr = no windup correction.
     */
    std::vector<PppObservation> buildObservations(
        const ObsEpoch& epoch, const std::array<double, 3>& rcv,
        const SessionContext& ctx, PhaseWindup* windup) const;

    /**
     * @brief Iterative code-only least squares with precise orbits and clocks.
     *
     * Works from any starting position, including the Earth centre, so the
     * RINEX header position is not needed. Rows with a residual above 5 sigma
     * are removed one by one.
     */
    CodeFix solveCode(const ObsEpoch& epoch, const std::array<double, 3>& start,
                      double zwd, const SessionContext& ctx) const;

    /// @brief Updates height-dependent troposphere inputs of ctx for a position.
    void updateContext(SessionContext& ctx, const std::array<double, 3>& rcv) const;

    /// @brief Zenith hydrostatic delay [m] used in the observations.
    double zenithHydrostatic(double latRad, double hM) const;

    /**
     * @brief One filter run with a fixed antenna.
     * @param arp          Start position of the antenna reference point, ECEF [m].
     * @param heldSigmaM   > 0: the start position is known with this accuracy.
     * @return             Results in the order of epochs, positions of the antenna reference point.
     */
    std::vector<PppResult> runStatic(const ObsFile& obs, const Eigen::Vector3d& arp,
                                     bool backward, double heldSigmaM) const;

    /// @brief Processes all epochs with a moving antenna.
    std::vector<PppResult> solveKinematic(const ObsFile& obs) const;

    /// @brief One kinematic filter run over all epochs, forward or backward.
    std::vector<PppResult> runKinematic(const ObsFile& obs, bool backward) const;

    /// @brief Merges forward and backward results weighted by their covariance.
    static std::vector<PppResult> combineRuns(const std::vector<PppResult>& fwd,
                                              const std::vector<PppResult>& bwd);

    Config                                        m_cfg;
    std::shared_ptr<Sp3Orbit>                     m_orbit;
    OsbFile                                       m_osb;
    AntexFile                                     m_antex;
    std::vector<std::unique_ptr<CorrectionModel>> m_corrections;

    /// Satellite antenna calibrations per PRN (pointers into m_antex).
    std::map<std::pair<GnssSystem, int>,
             std::vector<const AntennaCalib*>>    m_satAntenna;

    static constexpr double GPS_F1 = 1575.42e6;
    static constexpr double GPS_F2 = 1227.60e6;
    static constexpr double GAL_F1 = 1575.42e6;
    static constexpr double GAL_F5 = 1176.45e6;
    static constexpr double SPEED_OF_LIGHT = 299792458.0;

    static constexpr double GPS_ALPHA = (GPS_F1*GPS_F1) / (GPS_F1*GPS_F1 - GPS_F2*GPS_F2);
    static constexpr double GPS_BETA  = (GPS_F2*GPS_F2) / (GPS_F1*GPS_F1 - GPS_F2*GPS_F2);
    static constexpr double GAL_ALPHA = (GAL_F1*GAL_F1) / (GAL_F1*GAL_F1 - GAL_F5*GAL_F5);
    static constexpr double GAL_BETA  = (GAL_F5*GAL_F5) / (GAL_F1*GAL_F1 - GAL_F5*GAL_F5);

    static constexpr double GPS_LAMBDA_NL =
        SPEED_OF_LIGHT / (GPS_F1 + GPS_F2);
    static constexpr double GAL_LAMBDA_NL =
        SPEED_OF_LIGHT / (GAL_F1 + GAL_F5);

    bool isEnabled(GnssSystem system) const;

    /**
     * @brief Satellite state at signal transmission, rotated to the ECEF
     *        frame at reception.
     *
     * Transmission time in GPS time: t_tx = t_rx - P/c - dt_sat.  The
     * pseudorange already contains the receiver clock offset, so t_rx is the
     * receiver time tag of the epoch.  The Earth-rotation (Sagnac) rotation
     * uses the geometric travel time |r_sat - r_rcv| / c, NOT P/c, which
     * would include the receiver clock offset (hundreds of microseconds).
     *
     * @param system  Constellation.
     * @param prn     Satellite PRN.
     * @param tRx     Epoch time tag (receiver time).
     * @param pr      Pseudorange used for the travel time [m].
     * @param rcv     Approximate receiver ECEF [m].
     * @param sat     Output: satellite state (unrotated position, clock).
     * @param satRot  Output: satellite ECEF [m] rotated to reception frame.
     * @param tTx     Output: transmission time (GPS time).
     * @return        False if the orbit or the clock is unavailable.
     */
    bool satAtTransmission(GnssSystem system, int prn, const GpsTime& tRx,
                           double pr, const std::array<double, 3>& rcv,
                           SatState& sat, std::array<double, 3>& satRot,
                           GpsTime& tTx) const;

    PppObservation formIfObs(const SatObs& satObs, GnssSystem system) const;

    /// @brief Carrier phase [m] for frequency 1 or 2; lli receives its LLI flag.
    static double selectPhase(const SatObs& satObs, GnssSystem system,
                               int freqIdx, int* lli = nullptr);

    double osbCorrection(GnssSystem system, int prn,
                          const std::string& codeL1,
                          const std::string& codeL2) const;

    /**
     * @brief Satellite antenna PCO + nadir PCV range correction [m] (CoM -> phase center).
     *
     * The ANTEX entry is selected by PRN and validity window.  The body
     * frame follows the nominal yaw-steering attitude (z to Earth centre,
     * y = z x e_sun, x completes the frame).
     *
     * @return Value to ADD to the geometric CoM range; 0 if no calibration.
     */
    double satPcoCorrection(GnssSystem system, int prn, const GpsTime& t,
                            const std::array<double, 3>& sat,
                            const std::array<double, 3>& rcv) const;

    /**
     * @brief Receiver antenna PCO + PCV range correction [m] (ARP -> phase center).
     *
     * PCV is interpolated on the ANTEX zenith/azimuth grid per frequency and
     * combined into the IF combination like the PCO.
     *
     * @return Value to ADD to the geometric ARP range; 0 if no calibration.
     */
    double rcvAntCorrection(const AntennaCalib* cal, GnssSystem system,
                            const std::array<double, 3>& sat,
                            const std::array<double, 3>& rcv) const;

    /**
     * @brief Finds the receiver antenna calibration for an OBS header type.
     *
     * Exact type + radome match first; falls back to the same antenna with
     * radome "NONE".  Returns nullptr when the antenna is not calibrated.
     */
    const AntennaCalib* findReceiverAntenna(const std::string& antType) const;

    /// @brief IF combination of the PCO of one antenna [m], in its own frame.
    static bool ifPco(const AntennaCalib& cal, GnssSystem system,
                      std::array<double, 3>& pcoM);

    /// Azimuth value that selects the NOAZI row in ifPcv().
    static constexpr double NOAZI = -1.0;

    /// @brief IF combination of the PCV of one antenna [m] at zenith/azimuth [deg].
    static double ifPcv(const AntennaCalib& cal, GnssSystem system,
                        double zenDeg, double azDeg);
};

} // namespace loki::gnss
