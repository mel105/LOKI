#pragma once

#include <loki/gnss/gnssResult.hpp>
#include <loki/gnss/gnssConfig.hpp>

namespace loki::gnss {

/**
 * @brief Exports loki_gnss pipeline results to CSV files.
 *
 * Output files written to OUTPUT/CSV/:
 *
 *   gnss_<station>_spp_epochs.csv
 *     One row per valid SPP epoch.
 *
 *   gnss_<station>_spp_clk.csv
 *     RINEX-CLOCK-inspired receiver clock file.
 *
 *   gnss_<station>_spp_tropo.csv
 *     Per-epoch Saastamoinen ZHD/ZWD (constant std atmosphere).
 *
 *   gnss_<station>_ppp_epochs.csv
 *     One row per valid PPP epoch: position, clock, ZTD wet, ZTD total,
 *     convergence flag, residual RMS (code and phase).
 *
 *   gnss_<station>_ppp_tropo.csv
 *     Per-epoch Kalman-estimated ZTD wet and total ZTD.
 *
 *   gnss_<station>_ppp_trajectory.csv      (kinematic mode)
 *     One row per valid epoch: position, local E/N/U from the first epoch,
 *     velocity, formal sigmas and forward - backward difference.
 *
 *   gnss_<station>_ppp_trajectory.geojson  (kinematic mode, map_visualization)
 *     Track lines (WGS-84 lon/lat/h) split by solution quality and outages.
 *
 * Tables for the plots (one row per epoch or per epoch and satellite):
 *
 *   gnss_<station>_satcount.csv        tracked satellites by constellation
 *   gnss_<station>_sky.csv             elevation and azimuth, every SKY_STEP_S seconds
 *   gnss_<station>_spp_errors.csv      E/N/U from the reference or mean position
 *   gnss_<station>_spp_satellites.csv  elevation and code residual
 *   gnss_<station>_spp_isb.csv         inter-system biases (more constellations only)
 *   gnss_<station>_ppp_errors.csv      E/N/U with sigmas (not for a moving antenna
 *                                      without a reference position)
 *   gnss_<station>_ppp_satellites.csv  code and phase residual
 */
class GnssCsvExport {
public:
    explicit GnssCsvExport(const loki::GnssAppConfig& cfg);

    /**
     * @brief Exports all available CSV files for the completed result.
     * Individual exporters that have no data return immediately.
     */
    void exportAll(const GnssResult& result, const NavFile& nav, const ObsFile& obs) const;

    // Observation tables.
    void exportSatCount(const ObsFile& obs) const;
    void exportSky(const NavFile& nav, const ObsFile& obs) const;

    // SPP exports.
    void exportSppEpochs(const GnssResult& result) const;
    void exportClk(const std::vector<SppResult>& spp) const;
    void exportTropo(const std::vector<SppResult>& spp, const ObsFile& obs) const;
    void exportSppErrors(const GnssResult& result) const;
    void exportSppSatellites(const std::vector<SppResult>& spp) const;
    void exportSppIsb(const std::vector<SppResult>& spp) const;

    // PPP exports.
    void exportPppEpochs(const GnssResult& result) const;
    void exportPppTropo(const std::vector<PppResult>& ppp, const ObsFile& obs) const;
    void exportPppTrajectory(const std::vector<PppResult>& ppp) const;
    void exportPppGeoJson(const std::vector<PppResult>& ppp) const;
    void exportPppErrors(const GnssResult& result) const;
    void exportPppSatellites(const std::vector<PppResult>& ppp) const;

private:
    loki::GnssAppConfig m_cfg;
    std::string outPath(const std::string& tag) const;
};

} // namespace loki::gnss
