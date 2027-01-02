#pragma once

#include "loki/core/config.hpp"

#include <string>
#include <vector>

namespace loki {

// -- GnssConfig sub-configs (outside struct -- GCC 13 aggregate-init rule) ----

/**
 * @brief SPP solver configuration.
 */
struct GnssSppConfig {
    bool        enabled                {false};
    int         maxIterations          {20};
    double      convergenceThresholdM  {0.01};
    std::string weighting              {"elevation"}; ///< "elevation" | "uniform"
};

/**
 * @brief Atmospheric and physical correction switches.
 *
 * relativistic: removed -- satellite clock relativistic correction (dtr) is
 * always active inside KeplerOrbit::_keplerPropagate(). It cannot be disabled.
 */
struct GnssCorrectionsConfig {
    std::string ionosphere   {"klobuchar"};    ///< "klobuchar" | "ionex" | "none"
    std::vector<std::string> ionexFiles {};    ///< Maps for "ionex", one file per day; empty = looked up.
    std::string troposphere  {"saastamoinen"}; ///< "saastamoinen" | "vmf3" | "none"
    bool        sagnac       {true};
    bool        solidTides   {false};
    bool        oceanLoading {false};  ///< PPP only -- requires BLQ file
    bool        phaseWindup  {false};  ///< PPP only -- carrier phase
    bool        pcoPcv       {false};  ///< PPP only -- requires ANTEX
};

/**
 * @brief PPP solver configuration.
 */
struct GnssPppConfig {
    bool        enabled               {false};
    std::string sp3File               {};
    std::string clkFile               {};
    std::string antexFile             {};
    std::string vmf3File              {};
    std::string oceanLoadingBlq       {};
    std::string osbFile               {};       ///< OSB BIAS-SINEX file (CODE.OSB, for C1C->C1W correction).
    bool        ifCombination         {true};   ///< Use ionosphere-free combination (always true for PPP).
    bool        ambiguityResolution   {false};  ///< PPP-AR (requires OSB/FCB products, not yet implemented).
    int         maxIterations         {20};
    double      convergenceThresholdM {0.001};
};

/**
 * @brief GNSS product download configuration (loki_gnss --download).
 *
 * The same data directory is used to look up products when a file path
 * (nav_file, obs_file, ppp.sp3_file, ...) is left empty in the config.
 */
struct GnssDownloadConfig {
    std::string dataDir   {};  ///< Absolute data directory (default <workspace>/INPUT/GNSS/gnss_data).
    std::string stationId {};  ///< 9-char RINEX 3 station ID (e.g. GOPE00CZE). Empty = auto-detect.
    std::vector<std::string> products {};  ///< Products to download. Empty = chosen by task.
    std::vector<std::string> orbitProducts {"COD0MGXFIN", "COD0OPSFIN", "IGS0OPSFIN"}; ///< SP3+CLK sources in priority order.
    bool        overwrite {false};  ///< Re-download files that already exist.
    int         stallTimeoutS {60}; ///< Abort a transfer when no data arrives for this many seconds.
};

/**
 * @brief Kinematic mode configuration.
 * Used when mode = "kinematic" (vehicle, drone, vessel).
 */
struct GnssKinematicConfig {
    double processNoisePosM2s  {0.0};    ///< Extra position random walk on top of the velocity model [m^2/s]
    double processNoiseVelM2s3 {1.0};    ///< Velocity random walk [m^2/s^3] (acceleration noise)
    double processNoiseClkM2s  {1.0e4}; ///< Clock process noise [m^2/s]
    std::string filterDirection {"combined"}; ///< "combined" (forward + backward) | "forward"
    double convergedSigmaM     {0.10};   ///< Epoch is converged when the 3D position sigma is below [m]
    double maxGapS             {5.0};    ///< Longer data gap restarts position and ambiguities [s]
    double antennaHeightM      {0.0};    ///< Antenna above the reported point, e.g. rail head [m]; 0 = RINEX header
    bool   outputTrajectory    {true};   ///< Export trajectory CSV
    bool   mapVisualization    {false};  ///< Export trajectory as GeoJSON
};

/**
 * @brief RTK / Double-Difference configuration (post-processing).
 */
struct GnssRtkConfig {
    bool        enabled        {false};
    std::string baseObsFile    {};        ///< Base station OBS RINEX
    double      baseX          {0.0};     ///< Base station ECEF X [m]
    double      baseY          {0.0};
    double      baseZ          {0.0};
    std::string baseSource     {};        ///< e.g. "ITRF2020"
    int         maxIterations  {20};
    double      convergenceThresholdM {0.001};
};

/**
 * @brief Quality control and integrity configuration.
 */
struct GnssQualityConfig {
    bool raim      {false};
    bool residuals {false};
    bool dop       {false};
};

/**
 * @brief Known reference position for accuracy assessment.
 */
struct GnssReferencePositionConfig {
    bool        enabled {false};
    double      x       {0.0};
    double      y       {0.0};
    double      z       {0.0};
    std::string source  {};
};

/**
 * @brief Per-method figure enable/disable flags.
 *
 * Observation-level plots (satcount, elevation, skyplot) are independent
 * of the positioning method and live at the top level.
 * Method-specific plots are grouped under their solver (spp, ppp, rtk).
 */
struct GnssFiguresSppConfig {
    bool clockbias       {true};
    bool residuals       {true};
    bool isb             {true};
    bool positionEcef    {false};  ///< Raw ECEF X/Y/Z -- usually not needed
    bool positionError   {true};   ///< dX/dY/dZ vs reference
    bool positionScatter {true};   ///< Horizontal scatter dE vs dN
};

struct GnssFiguresPppConfig {
    bool positionError   {true};
    bool troposphere     {true};
    bool ambiguity       {true};
    bool clockBias       {true};
    bool diagnostics     {true};   ///< Sky, coordinates, satellites, residuals, trajectory
};

struct GnssFiguresRtkConfig {
    bool positionError   {true};
    bool baselineLength  {true};
};

struct GnssFiguresConfig {
    // Observation-level (always available after parse)
    bool satcount        {true};
    bool elevation       {true};
    bool skyplotConstellation {true};   ///< Skyplot coloured by constellation
    bool skyplotPrn      {true};        ///< Skyplot coloured by PRN
    bool dop             {true};

    // Method-specific
    GnssFiguresSppConfig spp{};
    GnssFiguresPppConfig ppp{};
    GnssFiguresRtkConfig rtk{};
};

/**
 * @brief Input files of a day that follows gnss.year / gnss.doy.
 *
 * Not read from JSON: filled when the OBS files span more than one day.
 */
struct GnssDayInputs {
    int         year    {0};
    int         doy     {0};
    std::string navFile {};
    std::string sp3File {};
    std::string clkFile {};
};

/**
 * @brief Top-level configuration for the loki_gnss pipeline.
 *
 * task:
 *   "parse"          -- parse NAV+OBS, produce summary and observation plots.
 *   "spp"            -- Single Point Positioning (broadcast ephemeris).
 *   "ppp"            -- Precise Point Positioning (SP3+CLK+ANTEX).
 *   "ppp_ar"         -- PPP with Ambiguity Resolution.
 *   "rtk"            -- Double-difference post-processing (requires base OBS).
 *   "kinematic_spp"  -- Kinematic SPP via Kalman filter (vehicle/train).
 *   "kinematic_ppp"  -- Kinematic PPP via Kalman filter.
 *
 * mode:
 *   "static"    -- station fixed, average over full session.
 *   "kinematic" -- position changes each epoch (vehicle, train, drone).
 */
struct GnssConfig {
    std::string  task              {"parse"};
    std::string  mode              {"static"};  ///< "static" | "kinematic"
    std::string  station           {"UNKN"};
    int          year              {0};
    int          doy               {0};
    std::string  crx2rnxPath       {};
    std::string  navFile           {};
    std::string  obsFile           {};   ///< First OBS file (label for protocol and product lookup).
    std::vector<std::string> obsFiles{}; ///< All OBS files of the session (obs_file list or wildcard).
    std::vector<GnssDayInputs> extraDays{}; ///< Products of the following days, see GnssDayInputs.
    std::vector<std::string> constellations {"GPS", "GLONASS", "GALILEO", "BEIDOU"};
    double       elevationMaskDeg  {10.0};

    GnssSppConfig               spp             {};
    GnssPppConfig               ppp             {};
    GnssRtkConfig               rtk             {};
    GnssKinematicConfig         kinematic       {};
    GnssCorrectionsConfig       corrections     {};
    GnssQualityConfig           quality         {};
    GnssReferencePositionConfig referencePosition{};
    GnssFiguresConfig           figures         {};
    GnssDownloadConfig          download        {};
};

// -----------------------------------------------------------------------------
//  GnssAppConfig
// -----------------------------------------------------------------------------

/**
 * @brief Complete configuration of the gnss program.
 *
 * Shared sections (workspace, input, output, plots, stats) come from the
 * base struct; GnssConfigLoader fills the gnss sections.
 */
struct GnssAppConfig : AppConfig {
    GnssConfig gnss;
};

} // namespace loki
