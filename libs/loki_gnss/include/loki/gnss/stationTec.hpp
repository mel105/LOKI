#pragma once

#include <loki/gnss/gnssTypes.hpp>
#include <loki/gnss/ionoConfig.hpp>
#include <loki/gnss/obsBiasParser.hpp>

#include <array>
#include <cstddef>
#include <limits>
#include <map>
#include <string>
#include <vector>

namespace loki::gnss {

/// @brief Point where a signal crosses the layer of the ionosphere, geocentric [deg].
struct PiercePoint {
    double latDeg{0.0};
    double lonDeg{0.0};
};

/**
 * @brief Crossing point of a signal with a thin spherical layer.
 *
 * @param latDeg        Geocentric latitude of the station [deg].
 * @param lonDeg        Longitude of the station [deg].
 * @param elevationDeg  Elevation of the satellite [deg].
 * @param azimuthDeg    Azimuth of the satellite [deg].
 * @param heightKm      Height of the layer [km].
 */
PiercePoint piercePoint(double latDeg, double lonDeg, double elevationDeg, double azimuthDeg, double heightKm);

/**
 * @brief Slant TEC divided by the vertical one.
 *
 * With modified = true the function of CODE (MSLM: layer at 506.7 km, zenith
 * angle times 0.9782), otherwise the plain layer at heightKm.
 */
double ionoMapping(double elevationDeg, double heightKm, bool modified);

/**
 * @brief Path of the first-order delay difference of two codes for 1 TECU [m], second minus first frequency.
 */
double metresPerTecu(double firstHz, double secondHz);

/// @brief Electrons between the station and one satellite at one time.
struct TecSample {
    GpsTime     time;
    double      elevationDeg{0.0};
    double      azimuthDeg  {0.0};
    PiercePoint pierce;
    double      mapping{1.0};           ///< Slant TEC divided by the vertical one.
    double      stecTecu{0.0};          ///< Along the signal.
    double      vtecTecu{0.0};          ///< Over the pierce point.
    double      roti{std::numeric_limits<double>::quiet_NaN()};   ///< [TECU/min]
};

/// @brief One satellite without an interruption of the phase.
struct TecArc {
    GnssSystem             system{GnssSystem::UNKNOWN};
    int                    prn{0};
    std::string            satellite;
    GpsTime                start, end;
    double                 codeScatterTecu{0.0};  ///< Code minus phase, standard deviation.
    double                 levelSigmaTecu{0.0};   ///< Expected error of the level given by the codes.
    double                 levelChangeTecu{0.0};  ///< Change of that level by the adjustment.
    std::vector<TecSample> samples;
};

/// @brief Bias of the receiver for two signals of a constellation.
struct ReceiverBias {
    GnssSystem  system{GnssSystem::UNKNOWN};
    std::string code1, code2;           ///< E.g. "C1C" and "C2W".
    double      ns{0.0};                ///< First minus second code, the same sign as in IONEX [ns].
    double      sigmaNs{0.0};           ///< Formal accuracy.
    double      tecuPerNs{0.0};         ///< Slant TEC that 1 ns means.
    bool        given{false};           ///< Known before, not estimated.
};

/// @brief Vertical TEC over the station.
struct ZenithTec {
    GpsTime     time;
    double      vtecTecu{0.0};
    double      sigmaTecu{0.0};         ///< Formal accuracy, the real errors are larger.
    double      northTecu{0.0};         ///< Change to the north [TECU/deg].
    double      eastTecu{0.0};          ///< Change to the east [TECU/deg of longitude].
    std::size_t nSamples{0};            ///< Samples within half a step.
};

/// @brief TEC of one station.
struct StationTecResult {
    std::array<double, 3>     position{};           ///< [m], ECEF
    bool                      fromCodes{false};     ///< Position computed from the codes, otherwise from the header.
    double                    latDeg{0.0}, lonDeg{0.0}, heightM{0.0};   ///< Geodetic.
    double                    geocentricLatDeg{0.0};
    double                    intervalS{0.0};
    std::vector<TecArc>       arcs;
    std::vector<ReceiverBias> biases;
    std::vector<ZenithTec>    zenith;
    double                    residualTecu{0.0};    ///< RMS of slant TEC against the smooth model.
    std::size_t               nInterruptions{0};    ///< Of the phase over the mask.
    std::size_t               nFastChanges{0};      ///< Jumps of the phases that are changes of the ionosphere, not slips.
    std::size_t               nShortArcs{0};        ///< Left out, shorter than the limit.
    std::vector<std::string>  withoutBias;          ///< Satellites left out, their biases are unknown.
};

/**
 * @brief Electrons in the ionosphere (TEC) from the two-frequency data of one station.
 *
 * The difference of two phases gives exact changes of the slant TEC, the
 * difference of two codes its level. Published biases of satellites are
 * removed. The bias of the receiver, small errors of the levels and a smooth
 * vertical TEC around the station (a quadratic surface that changes linearly
 * between nodes) are estimated together by least squares; signals at low and
 * high elevation see the same vertical TEC and this separates the bias.
 */
class StationTec {
public:
    /**
     * @param cfg            Settings of the computation.
     * @param systems        "GPS", "GALILEO".
     * @param elevMaskDeg    Elevation mask [deg].
     */
    StationTec(IonoConfig cfg, std::vector<std::string> systems, double elevMaskDeg);

    /**
     * @brief Computes TEC of all satellites.
     * @param biasNs  Known biases of the receiver [ns]; of other constellations they are estimated.
     * @throws DataException without usable two-frequency data or a position.
     */
    [[nodiscard]] StationTecResult compute(const ObsFile& obs, const NavFile& nav, const OsbFile& osb,
                                           const std::map<GnssSystem, double>& biasNs = {}) const;

private:
    void _adjust(StationTecResult& r) const;

    IonoConfig               m_cfg;
    std::vector<std::string> m_systems;
    double                   m_elevMaskDeg;
};

} // namespace loki::gnss
