#pragma once

#include <loki/gnss/gnssTypes.hpp>

#include <Eigen/Dense>
#include <map>
#include <set>
#include <utility>
#include <vector>

namespace loki::gnss {

// =============================================================================
//  PppFilterConfig
// =============================================================================

/**
 * @brief Configuration for PppFilter.
 *
 * Single-phase startup: carrier phase is used from the first epoch.
 * Ambiguities are bootstrapped as N = ifPhase - ifCode on first appearance.
 * The bootstrap absorbs any code bias; the phase residual is near zero by
 * construction, so the filter drives ZWD and position from phase innovations
 * (weight ~360 000x larger than code).  Code observations remain in the
 * update to weakly constrain the clock but cannot corrupt ZWD.
 *
 * ZWD convergence: with ~15 satellites and sigma_phase = 5 mm, ZWD sigma
 * drops below 1 cm within ~10 minutes.  No code-only pre-filter is needed.
 */
struct PppFilterConfig {
    // Process noise [m^2/s].
    double qPos    {1.0e-8};   ///< Position (static).
    double qClk    {100.0};    ///< Receiver clock random walk.
    double qZtd    {2.78e-8};  ///< ZWD random walk [m^2/s] -- ESA: 1 cm^2/h.
    double qZtdCode{1.0e-5};   ///< Unused (kept for ABI compatibility).
    double qAmb    {0.0};      ///< Ambiguity (0 = constant between slips).

    // Measurement noise.
    double sigmaCodeM {3.0};   ///< IF pseudorange sigma [m].
    double sigmaPhaseM{0.005}; ///< IF carrier-phase sigma [m].

    // Cycle slip.
    double gfSlipThreshM{0.35};

    // Outlier screening: a row whose post-fit residual |v|/sigma
    // exceeds outlierK is removed from the epoch update (0 = disabled).
    // A rejected phase row also resets the ambiguity of that satellite.
    double outlierK{5.0};

    // Convergence: position shift must stay below convergenceM for
    // convergenceEpochs consecutive epochs before m_converged is set.
    double convergenceM     {0.05};
    int    convergenceEpochs{10};

    // Initial covariance.
    double p0Pos{100.0};
    double p0Clk{1.0e10};
    double p0Ztd{0.25};    ///< Initial ZWD variance [m^2] -- sigma ~0.5 m.
    double p0Amb{1.0e6};
    double p0Isb{1.0e6};  ///< ISB initial variance [m^2] -- fast convergence, sigma~1000m.

    // Set to 0: use phase from the first epoch (recommended).
    int codeOnlyEpochs{0};

    // ZWD soft constraint: pseudo-observation pulling ZWD toward prior.
    // sigma=0.5 m allows the filter to deviate substantially from the
    // Saastamoinen prior and estimate the true ZWD from phase innovations.
    // Use 0.0 to disable the constraint entirely (not recommended).
    double sigmaZtdConstraint{0.25};  ///< Weak ZWD constraint [m] -- allows ±0.25 m from prior.

    // Epochs to keep an ambiguity state after satellite disappears.
    int ambiguityHoldEpochs{5};

    // Kinematic mode: velocity states VX, VY, VZ are added and the position
    // is propagated with a constant-velocity model.
    bool   kinematic{false};
    double qVel{1.0};             ///< Velocity random walk [m^2/s^3].
    double p0Vel{2500.0};         ///< Initial velocity variance [m^2/s^2] -- sigma 50 m/s.
    double convergedSigmaM{0.10}; ///< Kinematic: converged when the 3D position sigma is below [m].

    // Correlation time of code and phase errors (multipath) [s]. Epochs
    // closer together than this are not independent, so their noise is scaled
    // by sqrt(corrTime / dt). 0 = epochs are treated as independent.
    double codeCorrTimeS{0.0};
    double phaseCorrTimeS{0.0};

    // Geometry-free slip threshold growth with the epoch interval [m/s] and
    // elevation scaling (gfSlipThreshM / sin(el)).
    double gfSlipRateMs{0.0};
    bool   gfSlipElevScaling{true};

    // Horizontal gradients of the troposphere: two more states, NORTH and EAST.
    bool   gradients{false};
    double qGrad {6.9e-13};       ///< Gradient random walk [m^2/s] -- 0.05 mm/sqrt(h).
    double p0Grad{9.0e-6};        ///< Initial gradient variance [m^2] -- sigma 3 mm.

    explicit PppFilterConfig() = default;
};

// =============================================================================
//  PppObservation
// =============================================================================

/**
 * @brief One IF-combined satellite observation for PppFilter.
 *
 * Troposphere split:
 *   tropoZhdM = ZHD_zenith * mf_h(el)   [m, fixed slant ZHD]
 *   mfWet     = mf_w(el)                [dimensionless]
 *   mfNorth, mfEast = mf_g(el) * cos(az), sin(az), used with gradients only
 *
 * Filter model:
 *   tropo_slant = tropoZhdM + state(ZTD_wet) * mfWet + G_N * mfNorth + G_E * mfEast
 */
struct PppObservation {
    GnssSystem system{GnssSystem::UNKNOWN};
    int        prn{0};

    double ifCode{0.0};
    double ifPhase{0.0};

    double satX{0.0}, satY{0.0}, satZ{0.0};
    double satClkM{0.0};

    double tropoZhdM{0.0};
    double phaseWindupM{0.0};
    double pcoM{0.0};
    double mfWet{1.0};
    double mfNorth{0.0}, mfEast{0.0};

    double gfObs{0.0};
    double elevation{0.0};
    bool   lliSlip{false};  ///< Receiver flagged loss of lock (LLI bit 0) on a used phase.
    bool   valid{false};
};

// =============================================================================
//  PppSatResidual
// =============================================================================

/**
 * @brief Post-fit residuals for one satellite in one epoch.
 */
struct PppSatResidual {
    GnssSystem system{GnssSystem::UNKNOWN};
    int        prn{0};
    double     codeResM {0.0};   ///< Post-fit code residual [m].
    double     phaseResM{0.0};   ///< Post-fit phase residual [m].
    bool       hasPhase {false};
};

// =============================================================================
//  PppFilter
// =============================================================================

/**
 * @brief Sequential Kalman filter for PPP.
 *
 * State vector:
 *   [0-2]  X, Y, Z     ECEF [m]
 *   [3]    clk_GPS      receiver clock [m]
 *   [4]    ZTD_wet      zenith wet delay [m]
 *   [5-7]  VX, VY, VZ   ECEF velocity [m/s]  (kinematic mode only)
 *   next   G_N, G_E     gradients of the troposphere [m]  (with gradients only)
 *   next   ISB_GAL      Galileo ISB [m]  (added on first Galileo obs)
 *   rest   N_i          float IF ambiguities [m]  (added on first appearance)
 *
 * Both code and phase are used from the first epoch.  Ambiguities are
 * bootstrapped as N = ifPhase - ifCode, which absorbs any code biases.
 * The phase weight is ~360 000x larger than code, so ZWD is driven by
 * phase innovations and cannot be corrupted by code biases.
 */
class PppFilter {
public:
    using Config = PppFilterConfig;

    explicit PppFilter(Config cfg = Config{});

    void init(double approxX, double approxY, double approxZ,
              double ztdPrior = 0.1);

    /// @brief Sets the receiver clock state after a code-WLS bootstrap.
    void initClock(double clkM);

    /**
     * @brief Propagates the state by dt seconds.
     *
     * A negative dt runs the filter backward in time (kinematic smoothing):
     * the position is propagated with -|dt| and the process noise with |dt|.
     */
    void timeUpdate(double dt);

    /**
     * @brief Restarts the position and velocity states (kinematic mode).
     *
     * Used at the start and after a signal outage. ZWD and ISB are kept.
     */
    void restartPosition(double x, double y, double z);

    /// @brief Holds the position close to the current one: sigma [m] of every coordinate.
    void constrainPosition(double sigmaM);

    /// @brief Replaces the clock state, e.g. after a receiver clock jump.
    void restartClock(double clkM);

    /// @brief Drops all ambiguities (data gap or loss of all satellites).
    void resetAllAmbiguities();

    /**
     * @brief Drops ambiguities of satellites that are not observed.
     *
     * measurementUpdate() calls this itself; call it directly for epochs that
     * are skipped because of too few satellites.
     */
    void pruneAbsentSatellites(const std::vector<PppObservation>& obs);

    /**
     * @brief Kalman measurement update.
     *
     * @param obs          Vector of valid IF observations for this epoch.
     * @param residualsOut If non-null, filled with per-satellite post-fit
     *                     residuals (code + phase) after the update.
     * @return             True when the filter has converged.
     */
    bool measurementUpdate(const std::vector<PppObservation>& obs,
                           std::vector<PppSatResidual>* residualsOut = nullptr);

    void   position(double& x, double& y, double& z) const;
    /// @brief ECEF velocity [m/s]; zero in static mode.
    Eigen::Vector3d velocity() const;
    /// @brief 3x3 ECEF position covariance [m^2].
    Eigen::Matrix3d positionCovariance() const;
    /// @brief 3x3 ECEF velocity covariance [m^2/s^2]; zero in static mode.
    Eigen::Matrix3d velocityCovariance() const;
    double clockBiasM()  const;
    double ztdWetM()     const;
    double isbGalM()     const;
    /// @brief Gradients of the troposphere to the north and east [m]; zero when not estimated.
    Eigen::Vector2d gradients() const;
    /// @brief Formal sigmas of gradients() [m].
    Eigen::Vector2d gradientSigmas() const;
    /// @brief Number of observation rows rejected by outlier screening so far.
    int    rejectedCount() const { return m_rejectedCount; }

    /// @brief Returns formal sigma [m] for each position component.
    void   positionSigma(double& sx, double& sy, double& sz) const;
    /// @brief Returns formal sigma [m] for ZWD.
    double ztdSigmaM()   const;
    /// @brief Returns formal sigma [m] for receiver clock.
    double clkSigmaM()   const;

    bool   converged() const { return m_converged; }

    void resetAmbiguity(GnssSystem system, int prn);
    void reset();

private:
    Config          m_cfg;
    Eigen::VectorXd m_x;
    Eigen::MatrixXd m_P;
    bool            m_initialised{false};
    bool            m_converged{false};
    int             m_epochCount{0};
    int             m_rejectedCount{0};      ///< Rows removed by outlier screening.
    int             m_convergenceStreak{0};  ///< Consecutive epochs below threshold.
    int             m_isbGalIdx{-1};

    using SatKey = std::pair<GnssSystem, int>;
    std::map<SatKey, int>    m_ambIdx;
    std::map<SatKey, double> m_prevGf;
    std::map<SatKey, int>    m_satAbsentCount;
    std::set<SatKey>         m_pendingReset;  ///< Ambiguities to reset at the next epoch.

    double m_prevX{0.0}, m_prevY{0.0}, m_prevZ{0.0};
    double m_ztdPrior{0.135};

    static constexpr int BASE_DIM = 5;  ///< X, Y, Z, clock, ZWD.
    static constexpr int VEL_IDX  = 5;  ///< First velocity state (kinematic only).

    /// Size of the fixed part of the state vector.
    int baseDim() const { return gradIdx() + (m_cfg.gradients ? 2 : 0); }
    /// First of the two gradient states.
    int gradIdx() const { return m_cfg.kinematic ? BASE_DIM + 3 : BASE_DIM; }
    /// Delay of the troposphere in the direction of a satellite [m].
    double slantTropo(const PppObservation& o) const;
    /// Zeroes row and column i of the covariance and sets its variance.
    void decorrelate(int i, double variance);

    double m_lastDt{0.0};  ///< |dt| of the last time update [s].

    bool usePhase() const { return m_epochCount >= m_cfg.codeOnlyEpochs; }

    int  ensureIsbGal();
    static bool needsIsb(GnssSystem system);
    int  ensureAmbiguity(GnssSystem system, int prn, double bootstrapValue);
    void removeAmbiguity(GnssSystem system, int prn);
    void josephUpdate(const Eigen::MatrixXd& K,
                      const Eigen::MatrixXd& H,
                      const Eigen::MatrixXd& R);
    bool detectCycleSlip(GnssSystem system, int prn,
                          double gf_current, double elevRad);
    static double elevSigma(double sigmaBase, double elevRad);
};

} // namespace loki::gnss
