#include <loki/gnss/gnssAnalyzer.hpp>
#include <loki/gnss/broadcastOrbit.hpp>
#include <loki/gnss/correctionModel.hpp>
#include <loki/gnss/ionosphere.hpp>
#include <loki/gnss/troposphere.hpp>
#include <loki/gnss/solidTides.hpp>
#include <loki/gnss/sppSolver.hpp>
#include <loki/gnss/gnssProtocol.hpp>
#include <loki/gnss/plotGnss.hpp>
#include <loki/gnss/gnssCsvExport.hpp>
#include <loki/gnss/pppSolver.hpp>
#include <loki/gnss/relativity.hpp>
#include <loki/gnss/gnssSession.hpp>
#include <loki/gnss/sessionMerge.hpp>
#include <loki/geodesy/coordTransform.hpp>
#include <loki/math/ellipsoid.hpp>
#include <loki/core/exceptions.hpp>
#include <loki/core/logger.hpp>

#include <algorithm>
#include <map>
#include <set>
#include <cmath>
#include <iomanip>
#include <memory>
#include <numeric>
#include <optional>
#include <sstream>

using namespace loki;
using namespace loki::gnss;

namespace {

// Kinematic PPP tuning (see GnssKinematicConfig for the user options).
constexpr double KIN_SIGMA_ZWD0_M    = 0.15;   // initial ZWD sigma [m]
constexpr double KIN_GF_SLIP_M       = 0.05;   // L1-L2 jump below one common cycle [m]
constexpr double KIN_GF_SLIP_RATE_MS = 0.002;  // allowed ionospheric change [m/s]
// Error correlation time [s]. Calibrated on 8 windows of 21 min of 1 Hz data
// (GOPE 2024/075) processed as kinematic: the ratio of the true 3D error to
// the formal sigma drops from 3-12 to about 1.
constexpr double KIN_CORR_TIME_S     = 30.0;

} // namespace

// =============================================================================
//  Constructor
// =============================================================================

GnssAnalyzer::GnssAnalyzer(const GnssAppConfig& cfg)
    : m_cfg(cfg)
{}

// =============================================================================
//  _buildParseSummary
// =============================================================================

ParseResult GnssAnalyzer::_buildParseSummary(const NavFile& nav,
                                               const ObsFile& obs) const
{
    ParseResult pr;
    pr.nGpsEph      = nav.gpsEph.size();
    pr.nGalEph      = nav.galEph.size();
    pr.nGloEph      = nav.gloEph.size();
    pr.nBdsEph      = nav.bdsEph.size();
    pr.hasKlobuchar = (nav.ionoAlpha[0] != 0.0 || nav.ionoAlpha[1] != 0.0);

    ObsSummary& os  = pr.obs;
    os.station      = obs.receiver.markerName;
    os.receiverType = obs.receiver.receiverType;
    os.antennaType  = obs.receiver.antennaType;
    os.nEpochs      = obs.epochs.size();
    os.intervalSec  = obs.interval;

    if (!obs.epochs.empty()) {
        os.spanStartMjd = obs.epochs.front().time.toTimeStamp().mjd();
        os.spanEndMjd   = obs.epochs.back().time.toTimeStamp().mjd();

        std::size_t minS = SIZE_MAX, maxS = 0;
        double sumS = 0.0;

        std::map<char, std::set<std::string>> codesSeen;

        for (const auto& ep : obs.epochs) {
            const std::size_t n = ep.satellites.size();
            minS  = std::min(minS, n);
            maxS  = std::max(maxS, n);
            sumS += static_cast<double>(n);

            for (const auto& sat : ep.satellites) {
                char sysChar = '?';
                switch (sat.system) {
                    case GnssSystem::GPS:     ++os.nGps;     sysChar = 'G'; break;
                    case GnssSystem::GLONASS: ++os.nGlonass; sysChar = 'R'; break;
                    case GnssSystem::GALILEO: ++os.nGalileo; sysChar = 'E'; break;
                    case GnssSystem::BEIDOU:  ++os.nBeidou;  sysChar = 'C'; break;
                    case GnssSystem::SBAS:    ++os.nSbas;    sysChar = 'S'; break;
                    case GnssSystem::QZSS:    ++os.nQzss;    sysChar = 'J'; break;
                    default: break;
                }
                if (sysChar != '?') {
                    for (const auto& [code, val] : sat.obs)
                        codesSeen[sysChar].insert(code);
                }
            }
        }

        os.minSatsPerEpoch  = minS;
        os.maxSatsPerEpoch  = maxS;
        os.meanSatsPerEpoch = sumS / static_cast<double>(os.nEpochs);

        for (const auto& [ch, codes] : codesSeen)
            os.obsCodes[ch] = std::vector<std::string>(codes.begin(), codes.end());
    }

    return pr;
}

// =============================================================================
//  _runSpp
// =============================================================================

void GnssAnalyzer::_runSpp(const NavFile& nav, const ObsFile& obs, GnssResult& result) const
{
    const GnssConfig& gcfg = m_cfg.gnss;

    auto orbit = std::make_unique<BroadcastOrbit>();

    std::vector<std::unique_ptr<CorrectionModel>> corr;
    const IonexModel* maps = nullptr;       // owned by the solver
    if (gcfg.corrections.ionosphere != "none") {
        auto klobuchar       = std::make_unique<KlobucharModel>(nav.ionoAlpha, nav.ionoBeta);
        result.sppIonosphere = "klobuchar";
        std::optional<IonexFile> ionex;
        if (gcfg.corrections.ionosphere == "ionex") {
            ionex = readIonexFiles(gcfg.corrections.ionexFiles);
            if (!ionex) {
                result.sppIonosphere = "klobuchar, no IONEX maps were found";
                LOKI_WARNING("No IONEX maps, the ionosphere is corrected by Klobuchar. Run with --download.");
            }
        }
        if (ionex) {
            auto model = std::make_unique<IonexModel>(std::move(*ionex), std::move(klobuchar));
            maps       = model.get();
            corr.push_back(std::move(model));
        } else {
            corr.push_back(std::move(klobuchar));
        }
        LOKI_INFO(std::string("GnssAnalyzer: ionosphere = ") + (maps != nullptr ? "IONEX maps" : "Klobuchar"));
    } else {
        result.sppIonosphere = "none";
    }
    if (gcfg.corrections.troposphere == "saastamoinen") {
        corr.push_back(std::make_unique<SaastamoinenModel>());
        LOKI_INFO("GnssAnalyzer: troposphere = Saastamoinen");
    }
    if (gcfg.corrections.solidTides) {
        corr.push_back(std::make_unique<SolidTidesModel>());
        LOKI_INFO("GnssAnalyzer: solid Earth tides = IERS2010 step-1");
    }

    SppSolverConfig solverCfg;
    solverCfg.maxIterations         = gcfg.spp.maxIterations;
    solverCfg.convergenceThresholdM = gcfg.spp.convergenceThresholdM;
    solverCfg.weighting             = gcfg.spp.weighting;
    solverCfg.sagnac                = gcfg.corrections.sagnac;
    solverCfg.elevMaskDeg           = gcfg.elevationMaskDeg;
    solverCfg.constellations        = gcfg.constellations;

    SppSolver solver(solverCfg, std::move(orbit), std::move(corr));

    LOKI_INFO("GnssAnalyzer: running SPP for "
              + std::to_string(obs.epochs.size()) + " epochs...");

    result.spp        = solver.solveAll(obs, nav, gcfg);
    result.sppSummary = _computeSppSummary(result.spp);
    result.hasSpp     = true;
    if (maps == nullptr) return;
    std::ostringstream share;
    share << "ionex maps for " << std::fixed << std::setprecision(1) << maps->mapPercent() << " % of signals";
    if (maps->mapPercent() < 100.0) share << ", klobuchar scaled to the maps for the rest (outside their area or time)";
    result.sppIonosphere = share.str();
    LOKI_INFO("GnssAnalyzer: " + result.sppIonosphere);
}

// =============================================================================
//  _runPpp
// =============================================================================

std::vector<PppResult> GnssAnalyzer::_runPpp(const NavFile& /*nav*/,
                                               const ObsFile&  obs) const
{
    PreciseProducts products  = loadPreciseProducts(m_cfg.gnss);
    PppSolverConfig solverCfg = pppSolverConfig(m_cfg.gnss, products);

    ObsFile const* input = &obs;
    ObsFile        adjusted;
    if (m_cfg.gnss.mode == "kinematic") {
        const GnssKinematicConfig& k = m_cfg.gnss.kinematic;
        solverCfg.kinematic = true;
        solverCfg.combined  = (k.filterDirection == "combined");
        solverCfg.maxGapS   = k.maxGapS;

        PppFilterConfig& f  = solverCfg.filter;
        f.qPos              = k.processNoisePosM2s;
        f.qVel              = k.processNoiseVelM2s3;
        f.qClk              = k.processNoiseClkM2s;
        f.convergedSigmaM   = k.convergedSigmaM;
        // The ZWD prior enters once, through its initial variance: repeating
        // it every epoch would pin ZWD to the prior at high sampling rates.
        f.p0Ztd              = KIN_SIGMA_ZWD0_M * KIN_SIGMA_ZWD0_M;
        f.sigmaZtdConstraint = 0.0;
        // Signals are often blocked for a moment along a track. A satellite
        // that was lost for a single epoch gets a new ambiguity.
        f.ambiguityHoldEpochs = 1;
        f.gfSlipThreshM       = KIN_GF_SLIP_M;
        f.gfSlipRateMs        = KIN_GF_SLIP_RATE_MS;
        f.gfSlipElevScaling   = false;
        f.codeCorrTimeS       = KIN_CORR_TIME_S;
        f.phaseCorrTimeS      = KIN_CORR_TIME_S;

        if (k.antennaHeightM != 0.0) {
            adjusted = obs;
            adjusted.receiver.antDeltaH = k.antennaHeightM;
            input    = &adjusted;
        }
    }

    PppSolver solver(solverCfg, products.orbit, std::move(products.osb), std::move(products.antex));
    return solver.solveAll(*input, {}, m_cfg.gnss);
}

// =============================================================================
//  _computePppSummary
// =============================================================================

PppSummary GnssAnalyzer::_computePppSummary(
    const std::vector<PppResult>& results) const
{
    PppSummary s;
    s.nEpochsTotal = results.size();
    const bool kinematic = (m_cfg.gnss.mode == "kinematic");

    const bool hasRef = m_cfg.gnss.referencePosition.enabled;
    if (hasRef) {
        s.hasReference    = true;
        s.refX            = m_cfg.gnss.referencePosition.x;
        s.refY            = m_cfg.gnss.referencePosition.y;
        s.refZ            = m_cfg.gnss.referencePosition.z;
        s.referenceSource = m_cfg.gnss.referencePosition.source;
    }

    std::vector<double> xs, ys, zs, clks, ztds, nsats;
    std::vector<double> errors3d;
    double firstConvSec = -1.0;

    for (const auto& r : results) {
        if (!r.valid) continue;
        ++s.nEpochsValid;
        // A short or interrupted kinematic session may never converge.
        if (kinematic && !r.converged) {
            clks.push_back(r.clkBiasM);
            ztds.push_back(r.ztdWetM);
            nsats.push_back(static_cast<double>(r.nSats));
        }
        if (r.converged) {
            ++s.nEpochsConverged;
            if (firstConvSec < 0.0)
                firstConvSec = r.time.totalSeconds();
            xs.push_back(r.x);
            ys.push_back(r.y);
            zs.push_back(r.z);
            clks.push_back(r.clkBiasM);
            ztds.push_back(r.ztdWetM);
            nsats.push_back(static_cast<double>(r.nSats));

            if (hasRef) {
                const double ex = r.x - s.refX;
                const double ey = r.y - s.refY;
                const double ez = r.z - s.refZ;
                errors3d.push_back(std::sqrt(ex*ex + ey*ey + ez*ez));
            }
        }
    }

    if (!results.empty() && firstConvSec > 0.0) {
        const double startSec = results.front().time.totalSeconds();
        s.convergenceTimeMin = (firstConvSec - startSec) / 60.0;
    }

    auto mean = [](const std::vector<double>& v) {
        if (v.empty()) return 0.0;
        double sum = 0.0;
        for (double x : v) sum += x;
        return sum / static_cast<double>(v.size());
    };
    auto stddev = [&mean](const std::vector<double>& v) {
        if (v.size() < 2) return 0.0;
        const double m = mean(v);
        double ss = 0.0;
        for (double x : v) ss += (x-m)*(x-m);
        return std::sqrt(ss / static_cast<double>(v.size() - 1));
    };
    auto rms = [](const std::vector<double>& v) {
        if (v.empty()) return 0.0;
        double ss = 0.0;
        for (double x : v) ss += x*x;
        return std::sqrt(ss / static_cast<double>(v.size()));
    };

    s.meanX        = mean(xs);
    s.meanY        = mean(ys);
    s.meanZ        = mean(zs);
    s.stdX         = stddev(xs);
    s.stdY         = stddev(ys);
    s.stdZ         = stddev(zs);
    s.meanClkBiasM = mean(clks);
    s.meanZtdWetM  = mean(ztds);
    s.meanNSats    = mean(nsats);

    if (hasRef && !errors3d.empty()) {
        s.mean3dErrorM = mean(errors3d);
        s.std3dErrorM  = stddev(errors3d);
        s.rmsErrorM    = rms(errors3d);
    }

    s.kinematic = kinematic;
    if (s.kinematic) {
        // Distance is summed between points at least MIN_STEP_M apart, so
        // position noise of a standing vehicle does not add length.
        constexpr double MIN_STEP_M         = 1.0;
        constexpr double MAX_SPEED_SIGMA_MS = 5.0;
        std::vector<double> sigmas, diffs;
        const PppResult* anchor = nullptr;
        for (const auto& r : results) {
            if (!r.valid) continue;
            sigmas.push_back(std::sqrt(r.posCov.trace()));
            if (r.bothConverged) diffs.push_back(r.fwdBwdDiffM);
            // Right after an outage the velocity itself is not known yet.
            if (r.sigmaVelMs < MAX_SPEED_SIGMA_MS)
                s.maxSpeedMs = std::max(s.maxSpeedMs, std::hypot(r.velE, r.velN));
            if (!anchor) { anchor = &r; continue; }
            const double d = std::hypot(r.x - anchor->x, r.y - anchor->y, r.z - anchor->z);
            if (d >= MIN_STEP_M) { s.trackLengthM += d; anchor = &r; }
        }
        const auto quantile = [](std::vector<double>& v, double q) {
            if (v.empty()) return 0.0;
            std::sort(v.begin(), v.end());
            return v[static_cast<std::size_t>(q * static_cast<double>(v.size() - 1))];
        };
        s.medianSigma3dM = quantile(sigmas, 0.50);
        s.p95Sigma3dM    = quantile(sigmas, 0.95);
        s.nBothConverged = diffs.size();
        s.medianFwdBwdM  = quantile(diffs, 0.50);
        s.p95FwdBwdM     = quantile(diffs, 0.95);
    }

    return s;
}

// =============================================================================
//  _computeSppSummary
// =============================================================================

SppSummary GnssAnalyzer::_computeSppSummary(
    const std::vector<SppResult>& results) const
{
    SppSummary s;
    s.nEpochsTotal = results.size();

    static const loki::math::Ellipsoid wgs84 =
        loki::math::makeEllipsoid(loki::math::EllipsoidModel::WGS84);

    std::vector<double> xs, ys, zs, errs;

    for (const auto& r : results) {
        if (!r.valid) continue;
        ++s.nEpochsValid;
        if (r.converged) ++s.nEpochsConverged;
        xs.push_back(r.x);
        ys.push_back(r.y);
        zs.push_back(r.z);
        s.meanClkBiasM += r.clkBiasM;
        s.meanPdop     += r.pdop;
        s.meanNSats    += static_cast<double>(r.nSats);
    }

    if (s.nEpochsValid == 0) return s;

    const double n = static_cast<double>(s.nEpochsValid);

    auto mean = [&](const std::vector<double>& v) {
        return std::accumulate(v.begin(), v.end(), 0.0) / n;
    };
    auto stddev = [&](const std::vector<double>& v, double m) {
        double acc = 0.0;
        for (double x : v) acc += (x - m) * (x - m);
        return std::sqrt(acc / n);
    };

    s.meanX = mean(xs); s.meanY = mean(ys); s.meanZ = mean(zs);
    s.stdX  = stddev(xs, s.meanX);
    s.stdY  = stddev(ys, s.meanY);
    s.stdZ  = stddev(zs, s.meanZ);
    s.meanClkBiasM /= n;
    s.meanPdop     /= n;
    s.meanNSats    /= n;

    {
        const loki::geodesy::EcefPoint ep{s.meanX, s.meanY, s.meanZ};
        const loki::geodesy::GeodPoint gp = loki::geodesy::ecef2geod(ep, wgs84);
        s.meanLat = gp.lat;
        s.meanLon = gp.lon;
        s.meanH   = gp.h;
    }

    const GnssConfig& gcfg = m_cfg.gnss;
    if (gcfg.referencePosition.enabled) {
        s.hasReference    = true;
        s.refX            = gcfg.referencePosition.x;
        s.refY            = gcfg.referencePosition.y;
        s.refZ            = gcfg.referencePosition.z;
        s.referenceSource = gcfg.referencePosition.source;

        {
            const loki::geodesy::EcefPoint ep{s.refX, s.refY, s.refZ};
            const loki::geodesy::GeodPoint gp = loki::geodesy::ecef2geod(ep, wgs84);
            s.refLat = gp.lat;
            s.refLon = gp.lon;
            s.refH   = gp.h;
        }

        double sumErr2 = 0.0;
        for (const auto& r : results) {
            if (!r.valid) continue;
            const double dX = r.x - s.refX;
            const double dY = r.y - s.refY;
            const double dZ = r.z - s.refZ;
            const double e  = std::sqrt(dX*dX + dY*dY + dZ*dZ);
            errs.push_back(e);
            sumErr2 += e * e;
        }

        s.mean3dErrorM = mean(errs);
        s.std3dErrorM  = stddev(errs, s.mean3dErrorM);
        s.rmsErrorM    = std::sqrt(sumErr2 / n);
    }

    return s;
}

// =============================================================================
//  run
// =============================================================================

GnssResult GnssAnalyzer::run(const NavFile& nav, const ObsFile& obs) const
{
    GnssResult result;
    result.parse = _buildParseSummary(nav, obs);

    if (m_cfg.gnss.spp.enabled) {
        _runSpp(nav, obs, result);
    }

    if (m_cfg.gnss.ppp.enabled) {
        result.ppp        = _runPpp(nav, obs);
        result.pppSummary = _computePppSummary(result.ppp);
        result.hasPpp     = true;
    }

    GnssProtocol protocol(m_cfg);
    protocol.write(result);

    PlotGnss plotter(m_cfg, m_cfg.gnss.station);
    plotter.plotAll(result, nav, obs);

    GnssCsvExport exporter(m_cfg);
    exporter.exportAll(result, nav, obs);

    return result;
}
