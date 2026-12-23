#include <loki/gnss/gnssCsvExport.hpp>
#include <loki/gnss/keplerOrbit.hpp>
#include <loki/gnss/satVisibility.hpp>
#include <loki/geodesy/coordTransform.hpp>
#include <loki/io/csvTable.hpp>
#include <loki/math/ellipsoid.hpp>
#include <loki/core/exceptions.hpp>
#include <loki/core/logger.hpp>

#include <Eigen/Dense>

#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <limits>
#include <map>
#include <numbers>
#include <set>
#include <sstream>
#include <vector>

using namespace loki;
using namespace loki::gnss;

namespace fs = std::filesystem;

// =============================================================================
//  File-scope helpers
// =============================================================================

namespace {

std::pair<double,double> saastamoinenComponents(double lat_rad, double h_m)
{
    const double h = std::max(h_m, -1000.0);
    const double P = 1013.25 * std::pow(1.0 - 2.2557e-5 * h, 5.2568);
    const double T = 288.15 - 6.5e-3 * h;
    const double e = 6.108 * std::exp(17.15 * (T - 273.15) / (T - 38.25));
    const double zhd = 0.0022768 * P
        / (1.0 - 0.00266 * std::cos(2.0 * lat_rad) - 2.8e-7 * h);
    const double zwet = 0.002277 * (1255.0 / T + 0.05) * e;
    return {zhd, zwet};
}

std::string gpsToUtcStr(const GpsTime& t)
{
    const auto ts = t.toTimeStamp();
    std::ostringstream oss;
    oss << std::setfill('0')
        << std::setw(4) << ts.year()   << " "
        << std::setw(2) << ts.month()  << " "
        << std::setw(2) << ts.day()    << " "
        << std::setw(2) << ts.hour()   << " "
        << std::setw(2) << ts.minute() << " "
        << std::fixed << std::setprecision(6)
        << std::setw(9) << ts.second();
    return oss.str();
}

int dayOfYear(const GpsTime& t)
{
    const auto ts = t.toTimeStamp();
    int y = ts.year(), m = ts.month(), d = ts.day();
    static const int days[12] = {0,31,59,90,120,151,181,212,243,273,304,334};
    int doy = days[m - 1] + d;
    if (m > 2 && ((y%4==0 && y%100!=0) || y%400==0)) ++doy;
    return doy;
}

/// Time step of the satellite positions in the sky table [s].
constexpr double SKY_STEP_S      = 120.0;
constexpr double SECONDS_PER_DAY = 86400.0;

double toMjd(const GpsTime& t)
{
    return t.toTimeStamp().mjd();
}

/// RINEX satellite name, e.g. "G05".
std::string satName(GnssSystem system, int prn)
{
    char c = '?';
    switch (system) {
        case GnssSystem::GPS:     c = 'G'; break;
        case GnssSystem::GLONASS: c = 'R'; break;
        case GnssSystem::GALILEO: c = 'E'; break;
        case GnssSystem::BEIDOU:  c = 'C'; break;
        case GnssSystem::SBAS:    c = 'S'; break;
        case GnssSystem::QZSS:    c = 'J'; break;
        default: break;
    }
    std::ostringstream oss;
    oss << c << std::setw(2) << std::setfill('0') << prn;
    return oss.str();
}

/// Position the errors are measured from, with the rotation to E/N/U.
struct ErrorOrigin {
    Eigen::Vector3d position{Eigen::Vector3d::Zero()};
    Eigen::Matrix3d toEnu{Eigen::Matrix3d::Identity()};
    std::string     name;
};

/// The reference position, or the mean of the converged (else all valid) epochs.
template <typename Summary, typename Epoch>
ErrorOrigin errorOrigin(const Summary& summary, const std::vector<Epoch>& epochs)
{
    ErrorOrigin o;
    if (summary.hasReference) {
        o.position = {summary.refX, summary.refY, summary.refZ};
        o.name     = summary.referenceSource.empty() ? "reference position"
                                                     : summary.referenceSource;
    } else {
        const bool anyConverged = std::any_of(epochs.begin(), epochs.end(),
            [](const Epoch& e) { return e.valid && e.converged; });
        std::size_t n = 0;
        for (const Epoch& e : epochs) {
            if (!e.valid || (anyConverged && !e.converged)) continue;
            o.position += Eigen::Vector3d{e.x, e.y, e.z};
            ++n;
        }
        if (n > 0) o.position /= static_cast<double>(n);
        o.name = "mean position";
    }
    const auto wgs84 = loki::math::makeEllipsoid(loki::math::EllipsoidModel::WGS84);
    const auto g = loki::geodesy::ecef2geod(
        {o.position.x(), o.position.y(), o.position.z()}, wgs84);
    o.toEnu = loki::geodesy::ecefEnuRotMat(g.lat, g.lon);
    return o;
}

template <typename Epoch>
bool anyValid(const std::vector<Epoch>& epochs)
{
    return std::any_of(epochs.begin(), epochs.end(), [](const Epoch& e) { return e.valid; });
}

} // namespace

// =============================================================================
//  Constructor / outPath
// =============================================================================

GnssCsvExport::GnssCsvExport(const GnssAppConfig& cfg)
    : m_cfg(cfg)
{}

std::string GnssCsvExport::outPath(const std::string& tag) const
{
    return m_cfg.csvDir.string()
           + "/gnss_" + m_cfg.gnss.station + "_" + tag + ".csv";
}

// =============================================================================
//  exportAll
// =============================================================================

void GnssCsvExport::exportAll(const GnssResult& result, const NavFile& nav,
                              const ObsFile& obs) const
{
    fs::create_directories(m_cfg.csvDir);
    exportSatCount(obs);
    exportSky(nav, obs);
    if (result.hasSpp) {
        exportSppEpochs(result);
        exportClk(result.spp);
        exportTropo(result.spp, obs);
        exportSppErrors(result);
        exportSppSatellites(result.spp);
        exportSppIsb(result.spp);
    }
    if (result.hasPpp) {
        exportPppEpochs(result);
        exportPppTropo(result.ppp, obs);
        exportPppErrors(result);
        exportPppSatellites(result.ppp);
        if (result.pppSummary.kinematic && m_cfg.gnss.kinematic.outputTrajectory)
            exportPppTrajectory(result.ppp);
        if (result.pppSummary.kinematic && m_cfg.gnss.kinematic.mapVisualization)
            exportPppGeoJson(result.ppp);
    }
}

// =============================================================================
//  exportSppEpochs
// =============================================================================

void GnssCsvExport::exportSppEpochs(const GnssResult& result) const
{
    fs::create_directories(m_cfg.csvDir);
    const std::string path = outPath("spp_epochs");
    std::ofstream f(path);
    if (!f.is_open())
        throw IoException("GnssCsvExport: cannot open " + path);

    static const loki::math::Ellipsoid wgs84 =
        loki::math::makeEllipsoid(loki::math::EllipsoidModel::WGS84);
    constexpr double C = 299792458.0;

    f << "mjd;x_m;y_m;z_m;lat_deg;lon_deg;h_m;"
         "clk_m;clk_us;pdop;n_sats;converged;"
         "mean_residual_m;rms_residual_m\n";

    for (const auto& r : result.spp) {
        if (!r.valid) continue;
        const loki::geodesy::EcefPoint ep{r.x, r.y, r.z};
        const loki::geodesy::GeodPoint gp = loki::geodesy::ecef2geod(ep, wgs84);

        double meanRes = 0.0, rmsRes = 0.0;
        if (!r.residuals.empty()) {
            double sumAbs = 0.0, sumSq = 0.0;
            for (double res : r.residuals) { sumAbs += std::fabs(res); sumSq += res*res; }
            const double n = static_cast<double>(r.residuals.size());
            meanRes = sumAbs / n;
            rmsRes  = std::sqrt(sumSq / n);
        }

        f << std::fixed << std::setprecision(9) << r.time.toTimeStamp().mjd() << ";"
          << std::setprecision(4)
          << r.x << ";" << r.y << ";" << r.z << ";"
          << std::setprecision(9) << gp.lat << ";" << gp.lon << ";"
          << std::setprecision(4) << gp.h << ";"
          << r.clkBiasM << ";" << r.clkBiasM / C * 1.0e6 << ";"
          << std::setprecision(3) << r.pdop << ";"
          << r.nSats << ";"
          << (r.converged ? 1 : 0) << ";"
          << std::setprecision(4) << meanRes << ";" << rmsRes << "\n";
    }
    LOKI_INFO("GnssCsvExport: " + path);
}

// =============================================================================
//  exportClk
// =============================================================================

void GnssCsvExport::exportClk(const std::vector<SppResult>& spp) const
{
    fs::create_directories(m_cfg.csvDir);
    const std::string path = outPath("spp_clk");
    std::ofstream f(path);
    if (!f.is_open())
        throw IoException("GnssCsvExport: cannot open " + path);

    constexpr double C = 299792458.0;
    const std::string& sta = m_cfg.gnss.station;

    f << "# LOKI GNSS -- RECEIVER CLOCK OFFSET\n";
    f << "# Station   : " << sta << "\n";
    f << "# Format    : AR <station> <UTC epoch>  2  <clk_s>  <sigma_s>\n";
    f << "# Clock bias : GPS receiver clock from SPP LSQ [seconds]\n";
    f << "# Sigma      : estimated from pseudorange residual RMS / c\n";
    f << "# NOTE       : SPP sigma is approximate; use PPP for rigorous uncertainty\n";
    f << "#\n";

    for (const auto& r : spp) {
        if (!r.valid) continue;
        const double clk_s = r.clkBiasM / C;
        double sigma_s = 1.0 / C;
        if (!r.residuals.empty()) {
            double sumSq = 0.0;
            for (double res : r.residuals) sumSq += res * res;
            sigma_s = std::sqrt(sumSq / static_cast<double>(r.residuals.size())) / C;
        }
        f << "AR " << std::left << std::setw(5) << sta << " "
          << gpsToUtcStr(r.time) << "  2  "
          << std::scientific << std::setprecision(12)
          << clk_s << "  " << sigma_s << "\n";
    }
    LOKI_INFO("GnssCsvExport: " + path);
}

// =============================================================================
//  exportTropo  (SPP -- Saastamoinen standard atmosphere, constant ZHD/ZWD)
// =============================================================================

void GnssCsvExport::exportTropo(const std::vector<SppResult>& spp,
                                  const ObsFile& obs) const
{
    if (spp.empty()) return;
    fs::create_directories(m_cfg.csvDir);
    const std::string path = outPath("spp_tropo");
    std::ofstream f(path);
    if (!f.is_open())
        throw IoException("GnssCsvExport: cannot open " + path);

    static const loki::math::Ellipsoid wgs84 =
        loki::math::makeEllipsoid(loki::math::EllipsoidModel::WGS84);

    const loki::geodesy::EcefPoint staEcef{
        obs.receiver.approxX, obs.receiver.approxY, obs.receiver.approxZ};
    const loki::geodesy::GeodPoint staGeod = loki::geodesy::ecef2geod(staEcef, wgs84);
    const double lat_rad = staGeod.lat * (std::numbers::pi / 180.0);
    const double h_m     = staGeod.h;

    const auto [zhd, zwet] = saastamoinenComponents(lat_rad, h_m);
    const double ztd = zhd + zwet;

    const std::string& sta = m_cfg.gnss.station;

    f << "# LOKI GNSS -- TROPOSPHERE ZENITH DELAYS (Saastamoinen standard atmosphere)\n";
    f << "# Station     : " << sta << "\n";
    f << std::fixed << std::setprecision(4);
    f << "# Height [m]  : " << h_m << "\n";
    f << "# Zhd [mm]    : " << zhd  * 1000.0 << "\n";
    f << "# Zwet [mm]   : " << zwet * 1000.0 << "\n";
    f << "# ZTD [mm]    : " << ztd  * 1000.0 << "\n";
    f << "# NOTE        : ZHD and ZWD are constant (std atm); use PPP+VMF3 for epoch-varying ZWD\n";
    f << "#\n";
    f << "# epoch_utc;doy;sow;zhd_mm;zwet_mm;ztd_mm;mean_elev_deg;slant_delay_m\n";

    for (const auto& r : spp) {
        if (!r.valid) continue;
        double sumEl = 0.0; int nEl = 0;
        for (const auto& us : r.usedSats) { sumEl += us.elevation; ++nEl; }
        const double meanElDeg = (nEl > 0) ? sumEl / nEl : 15.0;
        const double sinEl     = std::max(std::sin(meanElDeg * (std::numbers::pi / 180.0)), 0.05);
        const double slant     = ztd / sinEl;

        const auto ts = r.time.toTimeStamp();
        std::ostringstream epoch;
        epoch << std::setfill('0')
              << std::setw(4) << ts.year()   << "-"
              << std::setw(2) << ts.month()  << "-"
              << std::setw(2) << ts.day()    << " "
              << std::setw(2) << ts.hour()   << ":"
              << std::setw(2) << ts.minute() << ":"
              << std::fixed << std::setw(6) << std::setprecision(3) << ts.second();

        f << epoch.str() << ";"
          << dayOfYear(r.time) << ";"
          << std::fixed << std::setprecision(1) << r.time.sow << ";"
          << std::setprecision(3)
          << zhd * 1000.0 << ";" << zwet * 1000.0 << ";" << ztd * 1000.0 << ";"
          << std::setprecision(2) << meanElDeg << ";"
          << std::setprecision(5) << slant << "\n";
    }
    LOKI_INFO("GnssCsvExport: " + path);
}

// =============================================================================
//  exportPppEpochs
//  One row per valid epoch: mjd; x; y; z; lat; lon; h; clk_m; ztd_wet_m;
//  ztd_total_m; n_sats; converged; code_rms_m; phase_rms_m
// =============================================================================

void GnssCsvExport::exportPppEpochs(const GnssResult& result) const
{
    fs::create_directories(m_cfg.csvDir);
    const std::string path = outPath("ppp_epochs");
    std::ofstream f(path);
    if (!f.is_open())
        throw IoException("GnssCsvExport: cannot open " + path);

    static const loki::math::Ellipsoid wgs84 =
        loki::math::makeEllipsoid(loki::math::EllipsoidModel::WGS84);
    constexpr double C = 299792458.0;

    f << "mjd;x_m;y_m;z_m;lat_deg;lon_deg;h_m;"
         "clk_m;clk_us;ztd_wet_m;ztd_total_m;"
         "n_sats;converged;code_rms_m;phase_rms_m\n";

    for (const auto& r : result.ppp) {
        if (!r.valid) continue;

        const loki::geodesy::EcefPoint ep{r.x, r.y, r.z};
        const loki::geodesy::GeodPoint gp = loki::geodesy::ecef2geod(ep, wgs84);

        // Compute RMS code and phase residuals from per-satellite residuals.
        auto residualRms = [&](bool phase) -> double {
            double s = 0.0; int n = 0;
            for (const auto& sr : r.satResiduals) {
                if (phase && !sr.hasPhase) continue;
                const double v = phase ? sr.phaseResM : sr.codeResM;
                s += v * v; ++n;
            }
            return (n > 0) ? std::sqrt(s / static_cast<double>(n)) : 0.0;
        };

        f << std::fixed << std::setprecision(9) << r.time.toTimeStamp().mjd() << ";"
          << std::setprecision(4)
          << r.x << ";" << r.y << ";" << r.z << ";"
          << std::setprecision(9) << gp.lat << ";" << gp.lon << ";"
          << std::setprecision(4) << gp.h << ";"
          << r.clkBiasM << ";"
          << r.clkBiasM / C * 1.0e6 << ";"
          << r.ztdWetM  << ";"
          << r.ztdTotalM << ";"
          << r.nSats << ";"
          << (r.converged ? 1 : 0) << ";"
          << std::setprecision(5) << residualRms(false) << ";"
          << residualRms(true) << "\n";
    }
    LOKI_INFO("GnssCsvExport: " + path);
}

// =============================================================================
//  exportPppTropo
//  Per-epoch: epoch; doy; sow; ztd_wet_m (filter); ztd_total_m; n_sats; converged
// =============================================================================

void GnssCsvExport::exportPppTropo(const std::vector<PppResult>& ppp,
                                    const ObsFile& /*obs*/) const
{
    if (ppp.empty()) return;
    fs::create_directories(m_cfg.csvDir);
    const std::string path = outPath("ppp_tropo");
    std::ofstream f(path);
    if (!f.is_open())
        throw IoException("GnssCsvExport: cannot open " + path);

    f << "# LOKI GNSS -- PPP TROPOSPHERE (Kalman-estimated ZTD wet)\n";
    f << "# ZTD_wet : estimated by Kalman filter (random-walk parameter)\n";
    f << "# ZTD_tot : ZHD (Saastamoinen std atm, fixed) + ZTD_wet (estimated)\n";
    f << "#\n";
    f << "# epoch_utc;doy;sow;ztd_wet_m;ztd_total_m;n_sats;converged\n";

    for (const auto& r : ppp) {
        if (!r.valid) continue;
        const auto ts = r.time.toTimeStamp();
        std::ostringstream epoch;
        epoch << std::setfill('0')
              << std::setw(4) << ts.year()   << "-"
              << std::setw(2) << ts.month()  << "-"
              << std::setw(2) << ts.day()    << " "
              << std::setw(2) << ts.hour()   << ":"
              << std::setw(2) << ts.minute() << ":"
              << std::fixed << std::setw(6) << std::setprecision(3) << ts.second();

        f << epoch.str() << ";"
          << dayOfYear(r.time) << ";"
          << std::fixed << std::setprecision(1) << r.time.sow << ";"
          << std::setprecision(5)
          << r.ztdWetM   << ";"
          << r.ztdTotalM << ";"
          << r.nSats << ";"
          << (r.converged ? 1 : 0) << "\n";
    }
    LOKI_INFO("GnssCsvExport: " + path);
}

// =============================================================================
//  exportPppTrajectory
// =============================================================================

void GnssCsvExport::exportPppTrajectory(const std::vector<PppResult>& ppp) const
{
    fs::create_directories(m_cfg.csvDir);
    const std::string path = outPath("ppp_trajectory");
    std::ofstream f(path);
    if (!f.is_open())
        throw IoException("GnssCsvExport: cannot open " + path);

    const auto wgs84 = loki::math::makeEllipsoid(loki::math::EllipsoidModel::WGS84);

    f << "mjd;epoch_utc;lat_deg;lon_deg;h_m;x_m;y_m;z_m;e_m;n_m;u_m;"
         "speed_kmh;vel_e_ms;vel_n_ms;vel_u_ms;"
         "sigma_e_m;sigma_n_m;sigma_u_m;n_sats;converged;fwd_bwd_diff_m\n";

    bool haveOrigin = false;
    Eigen::Vector3d origin = Eigen::Vector3d::Zero();
    Eigen::Matrix3d R0     = Eigen::Matrix3d::Identity();
    for (const auto& r : ppp) {
        if (!r.valid) continue;
        const Eigen::Vector3d p{r.x, r.y, r.z};
        const auto g = loki::geodesy::ecef2geod({r.x, r.y, r.z}, wgs84);
        const Eigen::Matrix3d R = loki::geodesy::ecefEnuRotMat(g.lat, g.lon);
        if (!haveOrigin) { origin = p; R0 = R; haveOrigin = true; }
        const Eigen::Vector3d enu = R0 * (p - origin);
        const Eigen::Matrix3d C   = R * r.posCov * R.transpose();
        const auto sigma = [&C](int i) { return std::sqrt(std::max(0.0, C(i, i))); };

        f << std::fixed << std::setprecision(9) << r.time.toTimeStamp().mjd() << ";"
          << gpsToUtcStr(r.time) << ";"
          << std::setprecision(9) << g.lat << ";" << g.lon << ";"
          << std::setprecision(4) << g.h << ";"
          << r.x << ";" << r.y << ";" << r.z << ";"
          << enu(0) << ";" << enu(1) << ";" << enu(2) << ";"
          << std::setprecision(3) << std::hypot(r.velE, r.velN) * 3.6 << ";"
          << std::setprecision(4)
          << r.velE << ";" << r.velN << ";" << r.velU << ";"
          << sigma(0) << ";" << sigma(1) << ";" << sigma(2) << ";"
          << r.nSats << ";" << (r.converged ? 1 : 0) << ";";
        if (r.fwdBwdDiffM >= 0.0) f << r.fwdBwdDiffM;
        f << "\n";
    }
    LOKI_INFO("GnssCsvExport: " + path);
}

// =============================================================================
//  exportPppGeoJson
// =============================================================================

void GnssCsvExport::exportPppGeoJson(const std::vector<PppResult>& ppp) const
{
    fs::create_directories(m_cfg.csvDir);
    std::string path = outPath("ppp_trajectory");
    path.replace(path.rfind(".csv"), 4, ".geojson");
    std::ofstream f(path);
    if (!f.is_open())
        throw IoException("GnssCsvExport: cannot open " + path);

    const auto wgs84 = loki::math::makeEllipsoid(loki::math::EllipsoidModel::WGS84);

    // One line per run of consecutive epochs with the same quality. A line
    // starts at the last point of the previous one so the track has no holes;
    // an epoch without a solution does interrupt it.
    struct Line { bool converged; std::vector<const PppResult*> pts; };
    std::vector<Line> lines;
    const PppResult* prev = nullptr;
    for (const auto& r : ppp) {
        if (!r.valid) { prev = nullptr; continue; }
        if (!prev || lines.back().converged != r.converged) {
            lines.push_back({r.converged, {}});
            if (prev) lines.back().pts.push_back(prev);
        }
        lines.back().pts.push_back(&r);
        prev = &r;
    }

    f << "{\"type\":\"FeatureCollection\",\"features\":[";
    bool firstLine = true;
    for (const auto& ln : lines) {
        if (ln.pts.size() < 2) continue;
        f << (firstLine ? "\n" : ",\n")
          << "{\"type\":\"Feature\",\"properties\":{\"converged\":"
          << (ln.converged ? "true" : "false")
          << ",\"start_utc\":\"" << gpsToUtcStr(ln.pts.front()->time)
          << "\",\"end_utc\":\""  << gpsToUtcStr(ln.pts.back()->time)
          << "\",\"stroke\":\"" << (ln.converged ? "#1f77b4" : "#ff7f0e")
          << "\",\"stroke-width\":3},"
          << "\"geometry\":{\"type\":\"LineString\",\"coordinates\":[";
        for (std::size_t i = 0; i < ln.pts.size(); ++i) {
            const auto g = loki::geodesy::ecef2geod(
                {ln.pts[i]->x, ln.pts[i]->y, ln.pts[i]->z}, wgs84);
            f << (i ? "," : "") << "[" << std::fixed << std::setprecision(8)
              << g.lon << "," << g.lat << "," << std::setprecision(3) << g.h << "]";
        }
        f << "]}}";
        firstLine = false;
    }
    f << "\n]}\n";
    LOKI_INFO("GnssCsvExport: " + path);
}

// =============================================================================
//  Tables for the plots
// =============================================================================

void GnssCsvExport::exportSatCount(const ObsFile& obs) const
{
    if (obs.epochs.empty()) return;
    const std::vector<std::pair<std::string, GnssSystem>> systems = {
        {"gps", GnssSystem::GPS}, {"glonass", GnssSystem::GLONASS},
        {"galileo", GnssSystem::GALILEO}, {"beidou", GnssSystem::BEIDOU}};

    std::vector<double> mjd;
    for (const auto& ep : obs.epochs) mjd.push_back(toMjd(ep.time));
    loki::io::CsvTable table;
    table.add("mjd", mjd);
    for (const auto& [name, system] : systems) {
        std::vector<double> count;
        for (const auto& ep : obs.epochs) {
            count.push_back(static_cast<double>(std::count_if(
                ep.satellites.begin(), ep.satellites.end(),
                [sys = system](const auto& sat) { return sat.system == sys; })));
        }
        table.add(name, count);
    }
    table.write(outPath("satcount"));
}

void GnssCsvExport::exportSky(const NavFile& nav, const ObsFile& obs) const
{
    const std::array<double, 3> station{
        obs.receiver.approxX, obs.receiver.approxY, obs.receiver.approxZ};
    std::vector<double> mjd, elevation, azimuth;
    std::vector<std::string> name;
    double last = -std::numeric_limits<double>::infinity();
    for (const auto& ep : obs.epochs) {
        const double t = toMjd(ep.time);
        // Half a second of tolerance: receiver epochs are not exact multiples.
        if ((t - last) * SECONDS_PER_DAY < SKY_STEP_S - 0.5) continue;
        last = t;
        for (const auto& sat : ep.satellites) {
            const SatState st = KeplerOrbit::compute(nav, sat.system, sat.prn, ep.time);
            if (!st.valid) continue;
            double el = 0.0, az = 0.0;
            SatVisibility::ecefToElevAzim({st.x, st.y, st.z}, station, el, az);
            if (el < 0.0) continue;
            mjd.push_back(t);
            name.push_back(satName(sat.system, sat.prn));
            elevation.push_back(el);
            azimuth.push_back(az);
        }
    }
    if (mjd.empty()) return;
    loki::io::CsvTable table;
    table.add("mjd", mjd);
    table.addText("satellite", name);
    table.add("elevation_deg", elevation);
    table.add("azimuth_deg", azimuth);
    table.write(outPath("sky"));
}

void GnssCsvExport::exportSppErrors(const GnssResult& result) const
{
    if (!anyValid(result.spp)) return;
    const ErrorOrigin origin = errorOrigin(result.sppSummary, result.spp);
    std::vector<double> mjd, e, n, u;
    for (const auto& r : result.spp) {
        if (!r.valid) continue;
        const Eigen::Vector3d d = origin.toEnu
            * (Eigen::Vector3d{r.x, r.y, r.z} - origin.position);
        mjd.push_back(toMjd(r.time));
        e.push_back(d.x());
        n.push_back(d.y());
        u.push_back(d.z());
    }
    loki::io::CsvTable table;
    table.add("mjd", mjd);
    table.add("e_m", e);
    table.add("n_m", n);
    table.add("u_m", u);
    table.addText("relative_to", {origin.name});
    table.write(outPath("spp_errors"));
}

void GnssCsvExport::exportSppSatellites(const std::vector<SppResult>& spp) const
{
    std::vector<double> mjd, elevation, residual;
    std::vector<std::string> name;
    for (const auto& r : spp) {
        if (!r.valid) continue;
        for (std::size_t i = 0; i < std::min(r.usedSats.size(), r.residuals.size()); ++i) {
            mjd.push_back(toMjd(r.time));
            name.push_back(satName(r.usedSats[i].system, r.usedSats[i].prn));
            elevation.push_back(r.usedSats[i].elevation);
            residual.push_back(r.residuals[i]);
        }
    }
    if (mjd.empty()) return;
    loki::io::CsvTable table;
    table.add("mjd", mjd);
    table.addText("satellite", name);
    table.add("elevation_deg", elevation);
    table.add("code_m", residual);
    table.write(outPath("spp_satellites"));
}

void GnssCsvExport::exportSppIsb(const std::vector<SppResult>& spp) const
{
    std::set<std::string> systems;
    for (const auto& r : spp) {
        if (!r.valid) continue;
        for (const auto& [name, value] : r.isbM) systems.insert(name);
    }
    if (systems.empty()) return;

    std::vector<double> mjd;
    std::map<std::string, std::vector<double>> isb;
    for (const auto& r : spp) {
        if (!r.valid) continue;
        mjd.push_back(toMjd(r.time));
        for (const auto& name : systems) {
            const auto it = r.isbM.find(name);
            isb[name].push_back(it != r.isbM.end() ? it->second
                                                   : std::numeric_limits<double>::quiet_NaN());
        }
    }
    loki::io::CsvTable table;
    table.add("mjd", mjd);
    for (const auto& [name, values] : isb) table.add(name, values);
    table.write(outPath("spp_isb"));
}

void GnssCsvExport::exportPppErrors(const GnssResult& result) const
{
    // Distances of a moving antenna from its own mean are not errors.
    if (result.pppSummary.kinematic && !result.pppSummary.hasReference) return;
    if (!anyValid(result.ppp)) return;
    const ErrorOrigin origin = errorOrigin(result.pppSummary, result.ppp);
    std::vector<double> mjd, e, n, u, sE, sN, sU, converged;
    for (const auto& r : result.ppp) {
        if (!r.valid) continue;
        const Eigen::Vector3d d = origin.toEnu
            * (Eigen::Vector3d{r.x, r.y, r.z} - origin.position);
        const Eigen::Vector3d sigma =
            (origin.toEnu * r.posCov * origin.toEnu.transpose()).diagonal().cwiseMax(0.0)
                .cwiseSqrt();
        mjd.push_back(toMjd(r.time));
        e.push_back(d.x());
        n.push_back(d.y());
        u.push_back(d.z());
        sE.push_back(sigma.x());
        sN.push_back(sigma.y());
        sU.push_back(sigma.z());
        converged.push_back(r.converged ? 1.0 : 0.0);
    }
    loki::io::CsvTable table;
    table.add("mjd", mjd);
    table.add("e_m", e);
    table.add("n_m", n);
    table.add("u_m", u);
    table.add("sigma_e_m", sE);
    table.add("sigma_n_m", sN);
    table.add("sigma_u_m", sU);
    table.add("converged", converged);
    table.addText("relative_to", {origin.name});
    table.write(outPath("ppp_errors"));
}

void GnssCsvExport::exportPppSatellites(const std::vector<PppResult>& ppp) const
{
    std::vector<double> mjd, code, phase, converged;
    std::vector<std::string> name;
    for (const auto& r : ppp) {
        if (!r.valid) continue;
        for (const auto& s : r.satResiduals) {
            mjd.push_back(toMjd(r.time));
            name.push_back(satName(s.system, s.prn));
            code.push_back(s.codeResM);
            phase.push_back(s.hasPhase ? s.phaseResM
                                       : std::numeric_limits<double>::quiet_NaN());
            converged.push_back(r.converged ? 1.0 : 0.0);
        }
    }
    if (mjd.empty()) return;
    loki::io::CsvTable table;
    table.add("mjd", mjd);
    table.addText("satellite", name);
    table.add("code_m", code);
    table.add("phase_m", phase);
    table.add("converged", converged);
    table.write(outPath("ppp_satellites"));
}
