#pragma once

#include <loki/gnss/gnssConfig.hpp>

namespace loki {

/**
 * @brief Two limits of one criterion: where the verdict changes to "warning" and to "bad".
 */
struct GnssQcLimit {
    double warning{0.0};
    double bad    {0.0};
};

/**
 * @brief Limits of the verdicts about the files (gnss_qc.limits).
 */
struct GnssQcLimits {
    GnssQcLimit epochsPercent      {99.0, 90.0};    ///< Recorded epochs, at least [%].
    GnssQcLimit observationsPercent{95.0, 80.0};    ///< Two-frequency data over the mask, at least [%].
    GnssQcLimit slipsPer1000       {2.0, 10.0};     ///< Interruptions of the phase in 1000 data, at most.
    GnssQcLimit multipathM         {0.6, 1.2};      ///< RMS of multipath and noise of a code, at most [m].
    GnssQcLimit signalDbHz         {38.0, 30.0};    ///< Mean signal strength at high elevation, at least [dB-Hz].
    GnssQcLimit headerPositionM    {100.0, 10000.0};///< Position in the header against the computed one, at most [m].

    GnssQcLimit productsPercent    {99.0, 90.0};    ///< Epochs of SP3 and CLK, in the file and of a satellite, at least [%].
    GnssQcLimit orbitFitM          {2.0, 10.0};     ///< RMS distance of SP3 positions from the computed orbit, at most [m].
    GnssQcLimit positionErrorM     {0.1, 1.0};      ///< Error of a single SP3 position against its neighbours, at most [m].
    GnssQcLimit clockJumpNs        {1.0, 10.0};     ///< Jump of a satellite clock, at most [ns].
    GnssQcLimit clockDifferenceNs  {0.5, 5.0};      ///< RMS difference of the clocks in CLK and SP3, at most [ns].
    GnssQcLimit broadcastRangeM    {5.0, 15.0};     ///< RMS effect of NAV errors on a distance, at most [m].
    double      satellitesPercent  {10.0};          ///< So many satellites over "bad" make a product bad [%].
};

/**
 * @brief Detection of interruptions of the carrier phase (gnss_qc.slips).
 */
struct GnssQcSlips {
    double geometryFreeM {0.05};    ///< Jump of the difference of two phases over 30 deg of elevation [m].
    double wideLaneCycles{0.75};    ///< Jump of the wide-lane ambiguity [cycles].
};

/**
 * @brief Configuration of the program loki_gnss_qc (section "gnss_qc").
 */
struct GnssQcConfig {
    GnssQcSlips  slips {};
    GnssQcLimits limits{};
    double       minArcMinutes{10.0};   ///< Shorter arcs are not used for multipath [min].
};

/**
 * @brief Complete configuration of loki_gnss_qc.
 *
 * The section "gnss" has the same keys as in loki_gnss: input files, station,
 * day, constellations, elevation mask and download.
 */
struct GnssQcAppConfig : GnssAppConfig {
    GnssQcConfig gnssQc;
};

} // namespace loki
