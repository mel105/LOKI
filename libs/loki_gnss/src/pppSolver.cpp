#include <loki/gnss/pppSolver.hpp>
#include <loki/gnss/troposphere.hpp>
#include <loki/gnss/gnssUtils.hpp>
#include <loki/gnss/relativity.hpp>
#include <loki/gnss/solidTides.hpp>
#include <loki/gnss/satVisibility.hpp>
#include <loki/gnss/antexParser.hpp>
#include <loki/geodesy/coordTransform.hpp>
#include <loki/math/ellipsoid.hpp>
#include <loki/core/exceptions.hpp>
#include <loki/core/logger.hpp>

#include <Eigen/Dense>
#include <algorithm>
#include <cmath>
#include <numbers>
#include <set>

using namespace loki;
using namespace loki::gnss;

// =============================================================================
//  Constructor
// =============================================================================

PppSolver::PppSolver(Config                                        cfg,
                     std::shared_ptr<Sp3Orbit>                     orbit,
                     OsbFile                                       osb,
                     AntexFile                                     antex,
                     std::vector<std::unique_ptr<CorrectionModel>> corrections)
    : m_cfg(std::move(cfg))
    , m_orbit(std::move(orbit))
    , m_osb(std::move(osb))
    , m_antex(std::move(antex))
    , m_corrections(std::move(corrections))
{
    if (!m_orbit)
        throw ConfigException("PppSolver: Sp3Orbit must not be null.");

    // Index satellite antennas by PRN.  ANTEX column 21-40 of TYPE / SERIAL
    // NO holds the PRN code (e.g. "G01") for satellite entries.
    for (const auto& cal : m_antex.antennas) {
        if (!cal.satellite || cal.serialNo.size() < 2) continue;
        GnssSystem sys = GnssSystem::UNKNOWN;
        if      (cal.serialNo[0] == 'G') sys = GnssSystem::GPS;
        else if (cal.serialNo[0] == 'E') sys = GnssSystem::GALILEO;
        else continue;
        try {
            const int prn = std::stoi(cal.serialNo.substr(1));
            m_satAntenna[{sys, prn}].push_back(&cal);
        } catch (const std::exception&) {
            continue;
        }
    }
}

// =============================================================================
//  isEnabled
// =============================================================================

bool PppSolver::isEnabled(GnssSystem system) const
{
    const std::string name = [&]() -> std::string {
        switch (system) {
            case GnssSystem::GPS:     return "GPS";
            case GnssSystem::GALILEO: return "GALILEO";
            default:                  return "";
        }
    }();
    if (name.empty()) return false;
    return std::find(m_cfg.constellations.begin(),
                     m_cfg.constellations.end(), name)
           != m_cfg.constellations.end();
}

// =============================================================================
//  satAtTransmission
// =============================================================================

namespace {

void shiftSeconds(GpsTime& t, double dtSec)
{
    constexpr double SECONDS_PER_WEEK = 604800.0;
    t.sow += dtSec;
    while (t.sow < 0.0)               { t.sow += SECONDS_PER_WEEK; --t.week; }
    while (t.sow >= SECONDS_PER_WEEK) { t.sow -= SECONDS_PER_WEEK; ++t.week; }
}

int dayOfYear(const GpsTime& t)
{
    const auto ts = t.toTimeStamp();
    static const int mdays[12] = {0,31,59,90,120,151,181,212,243,273,304,334};
    const int year = ts.year();
    int doy = mdays[ts.month() - 1] + ts.day();
    if (ts.month() > 2 && ((year%4==0 && year%100!=0) || year%400==0)) ++doy;
    return doy;
}

} // namespace

bool PppSolver::satAtTransmission(GnssSystem system, int prn,
                                  const GpsTime& tRx, double pr,
                                  const std::array<double, 3>& rcv,
                                  SatState& sat, std::array<double, 3>& satRot,
                                  GpsTime& tTx) const
{
    tTx = tRx;
    shiftSeconds(tTx, -pr / SPEED_OF_LIGHT);

    // First pass gives the satellite clock; second pass uses the
    // transmission time corrected by it (dt_sat reaches ~1 ms, i.e. a
    // satellite displacement of several metres along the orbit).
    sat = m_orbit->compute({}, system, prn, tTx);
    if (!sat.valid) return false;
    shiftSeconds(tTx, -sat.clkBias);
    sat = m_orbit->compute({}, system, prn, tTx);
    if (!sat.valid) return false;

    const double dx  = sat.x - rcv[0];
    const double dy  = sat.y - rcv[1];
    const double dz  = sat.z - rcv[2];
    const double tof = std::sqrt(dx*dx + dy*dy + dz*dz) / SPEED_OF_LIGHT;
    satRot = Relativity::rotateSatPosition({sat.x, sat.y, sat.z}, tof);
    return true;
}

// =============================================================================
//  osbCorrection
// =============================================================================

double PppSolver::osbCorrection(GnssSystem system, int prn,
                                 const std::string& codeL1,
                                 const std::string& codeL2) const
{
    if (!m_cfg.applyOsb || m_osb.records.empty()) return 0.0;

    constexpr double NS_TO_M = SPEED_OF_LIGHT / 1.0e9;

    // Each code observation is corrected by its own OSB. The clock product
    // is consistent with an IF combination whose OSBs cancel (CODE: GPS
    // C1W/C2W, Galileo C1C/C5Q), so no explicit reference signal is needed.
    if (system != GnssSystem::GPS && system != GnssSystem::GALILEO) return 0.0;
    if (!m_osb.hasBias(system, prn, codeL1) || !m_osb.hasBias(system, prn, codeL2))
        return 0.0;

    const double alpha = (system == GnssSystem::GPS) ? GPS_ALPHA : GAL_ALPHA;
    const double beta  = (system == GnssSystem::GPS) ? GPS_BETA  : GAL_BETA;
    return -(alpha * m_osb.getBiasNs(system, prn, codeL1)
           - beta  * m_osb.getBiasNs(system, prn, codeL2)) * NS_TO_M;
}

// =============================================================================
//  ifPco
// =============================================================================

bool PppSolver::ifPco(const AntennaCalib& cal, GnssSystem system,
                      std::array<double, 3>& pcoM)
{
    if (system != GnssSystem::GPS && system != GnssSystem::GALILEO) return false;
    const auto offset = ionosphereFreeOffset(cal, system);
    if (!offset) return false;
    pcoM = {offset->x(), offset->y(), offset->z()};
    return true;
}

// =============================================================================
//  satPcoCorrection
//
//  SP3 gives the satellite Centre of Mass (CoM); the CLK product is
//  consistent with the Antenna Phase Centre (APC) of the IGS ANTEX model.
//  ANTEX satellite PCO columns are body-frame X, Y, Z [mm].
//
//  Nominal yaw-steering body frame (IGS convention):
//    e_z = -r_sat / |r_sat|                 (towards Earth centre)
//    e_y = e_z x e_sun / |e_z x e_sun|      (e_sun: satellite -> Sun)
//    e_x = e_y x e_z
//  APC = CoM + R * pco; range(APC) = range(CoM) - dot(R * pco, e_los)
//  where e_los points from the satellite to the receiver.
// =============================================================================

double PppSolver::satPcoCorrection(GnssSystem system, int prn,
                                   const GpsTime& t,
                                   const std::array<double, 3>& sat,
                                   const std::array<double, 3>& rcv) const
{
    const auto it = m_satAntenna.find({system, prn});
    if (it == m_satAntenna.end()) return 0.0;

    const double tSec = t.totalSeconds();
    const AntennaCalib* cal = nullptr;
    for (const AntennaCalib* c : it->second)
        if (c->isValidAt(tSec)) { cal = c; break; }
    if (!cal) return 0.0;

    std::array<double, 3> pco{};
    if (!ifPco(*cal, system, pco)) return 0.0;

    const Eigen::Vector3d rs{sat[0], sat[1], sat[2]};
    const auto sunArr = SolidTidesModel::sunEcef(t.week, t.sow);
    const Eigen::Vector3d sun{sunArr[0], sunArr[1], sunArr[2]};

    const Eigen::Matrix3d axes = satelliteAxes(rs, sun);
    if (!axes.allFinite() || axes.col(1).norm() < 0.5) return 0.0;   // the Sun is exactly in the nadir line
    const Eigen::Vector3d pcoEcef = axes * Eigen::Vector3d{pco[0], pco[1], pco[2]};
    const Eigen::Vector3d los =
        (Eigen::Vector3d{rcv[0], rcv[1], rcv[2]} - rs).normalized();

    // Satellite PCV: NOAZI row at the nadir angle (azimuth-dependent rows
    // need the actual yaw attitude, which is not modelled).
    constexpr double RAD_TO_DEG = 180.0 / std::numbers::pi;
    const double nadirDeg = std::acos(std::clamp(los.dot(axes.col(2)), -1.0, 1.0)) * RAD_TO_DEG;

    return -pcoEcef.dot(los) + ifPcv(*cal, system, nadirDeg, NOAZI);
}

// =============================================================================
//  findReceiverAntenna
// =============================================================================

const AntennaCalib* PppSolver::findReceiverAntenna(
    const std::string& antType) const
{
    if (antType.empty()) return nullptr;

    // OBS header and ANTEX both use A20: 16 chars type + 4 chars radome.
    const auto trimRight = [](std::string s) {
        const auto p = s.find_last_not_of(' ');
        return (p == std::string::npos) ? std::string{} : s.substr(0, p + 1);
    };
    std::string padded = antType;
    padded.resize(20, ' ');
    const std::string exact  = trimRight(padded);
    const std::string noneRd = trimRight(padded.substr(0, 16) + "NONE");

    const AntennaCalib* fallback = nullptr;
    for (const auto& cal : m_antex.antennas) {
        if (cal.satellite) continue;
        if (cal.antennaType == exact) return &cal;
        if (!fallback && cal.antennaType == noneRd) fallback = &cal;
    }
    return fallback;
}

// =============================================================================
//  rcvAntCorrection
//
//  ANTEX receiver PCO columns are North, East, Up [mm] of the APC relative
//  to the ARP.  range(APC) = range(ARP) - dot(pco_ecef, e_los), with e_los
//  pointing from the receiver to the satellite.
// =============================================================================

double PppSolver::rcvAntCorrection(const AntennaCalib* cal, GnssSystem system,
                                   const std::array<double, 3>& sat,
                                   const std::array<double, 3>& rcv) const
{
    if (!cal) return 0.0;
    std::array<double, 3> neu{};
    if (!ifPco(*cal, system, neu)) return 0.0;

    const loki::geodesy::GeodPoint g = loki::geodesy::ecef2geod(
        {rcv[0], rcv[1], rcv[2]},
        loki::math::makeEllipsoid(loki::math::EllipsoidModel::WGS84));
    // ecefEnuRotMat gives enu = R * ecef_delta, so ecef_delta = R^T * enu.
    const Eigen::Matrix3d R = loki::geodesy::ecefEnuRotMat(g.lat, g.lon);
    const Eigen::Vector3d pcoEcef =
        R.transpose() * Eigen::Vector3d{neu[1], neu[0], neu[2]};

    const Eigen::Vector3d los =
        (Eigen::Vector3d{sat[0], sat[1], sat[2]}
         - Eigen::Vector3d{rcv[0], rcv[1], rcv[2]}).normalized();

    // PCV: range to the phase center grows by the tabulated variation.
    constexpr double RAD_TO_DEG = 180.0 / std::numbers::pi;
    const Eigen::Vector3d enu = R * los;
    const double zenDeg = 90.0 - std::asin(std::clamp(enu[2], -1.0, 1.0)) * RAD_TO_DEG;
    double azDeg = std::atan2(enu[0], enu[1]) * RAD_TO_DEG;
    if (azDeg < 0.0) azDeg += 360.0;

    return -pcoEcef.dot(los) + ifPcv(*cal, system, zenDeg, azDeg);
}

// =============================================================================
//  ifPcv
// =============================================================================

double PppSolver::ifPcv(const AntennaCalib& cal, GnssSystem system,
                        double zenDeg, double azDeg)
{
    const char* lbl1 = nullptr;
    const char* lbl2 = nullptr;
    double alpha = 0.0, beta = 0.0;
    if (system == GnssSystem::GPS) {
        lbl1 = "G01"; lbl2 = "G02"; alpha = GPS_ALPHA; beta = GPS_BETA;
    } else if (system == GnssSystem::GALILEO) {
        lbl1 = "E01"; lbl2 = "E05"; alpha = GAL_ALPHA; beta = GAL_BETA;
    } else {
        return 0.0;
    }

    const AntennaFreq* f1 = nullptr;
    const AntennaFreq* f2 = nullptr;
    for (const auto& f : cal.freqs) {
        if (f.obsCode == lbl1) f1 = &f;
        else if (f.obsCode == lbl2) f2 = &f;
    }
    if (!f1 || !f2) return 0.0;

    constexpr double MM_TO_M = 1.0e-3;
    return (alpha * pcvMm(f1->pcv, zenDeg, azDeg)
          - beta  * pcvMm(f2->pcv, zenDeg, azDeg)) * MM_TO_M;
}

// =============================================================================
//  selectPhase
// =============================================================================

double PppSolver::selectPhase(const SatObs& satObs,
                               GnssSystem    system,
                               int           freqIdx,
                               int*          lli)
{
    std::vector<std::string> codes;
    double freq = 0.0;

    if (system == GnssSystem::GPS) {
        if (freqIdx == 1) { codes = {"L1C", "L1W", "L1X"}; freq = GPS_F1; }
        else              { codes = {"L2W", "L2C", "L2X"}; freq = GPS_F2; }
    } else if (system == GnssSystem::GALILEO) {
        if (freqIdx == 1) { codes = {"L1C", "L1X"};        freq = GAL_F1; }
        else              { codes = {"L5Q", "L5X"};         freq = GAL_F5; }
    } else {
        return 0.0;
    }

    if (freq == 0.0) return 0.0;
    const double lambda = SPEED_OF_LIGHT / freq;

    for (const auto& code : codes) {
        const auto it = satObs.obs.find(code);
        if (it != satObs.obs.end() && it->second.valid && it->second.value != 0.0) {
            if (lli) *lli = it->second.lli;
            return it->second.value * lambda;
        }
    }
    return 0.0;
}

// =============================================================================
//  formIfObs
// =============================================================================

PppObservation PppSolver::formIfObs(const SatObs& satObs,
                                     GnssSystem    system) const
{
    PppObservation o;
    o.system = system;
    o.prn    = satObs.prn;

    double p1 = 0.0, p2 = 0.0;
    std::string codeL1, codeL2;

    if (system == GnssSystem::GPS) {
        for (const auto& code : {"C1C", "C1W", "C1X"}) {
            const auto it = satObs.obs.find(code);
            if (it != satObs.obs.end() && it->second.valid && it->second.value > 0.0)
                { p1 = it->second.value; codeL1 = code; break; }
        }
        for (const auto& code : {"C2W", "C2C", "C2X"}) {
            const auto it = satObs.obs.find(code);
            if (it != satObs.obs.end() && it->second.valid && it->second.value > 0.0)
                { p2 = it->second.value; codeL2 = code; break; }
        }
    } else if (system == GnssSystem::GALILEO) {
        for (const auto& code : {"C1C", "C1X"}) {
            const auto it = satObs.obs.find(code);
            if (it != satObs.obs.end() && it->second.valid && it->second.value > 0.0)
                { p1 = it->second.value; codeL1 = code; break; }
        }
        for (const auto& code : {"C5Q", "C5X"}) {
            const auto it = satObs.obs.find(code);
            if (it != satObs.obs.end() && it->second.valid && it->second.value > 0.0)
                { p2 = it->second.value; codeL2 = code; break; }
        }
    }

    if (p1 == 0.0 || p2 == 0.0) return o;

    int lli1 = 0, lli2 = 0;
    const double l1 = selectPhase(satObs, system, 1, &lli1);
    const double l2 = selectPhase(satObs, system, 2, &lli2);
    if (l1 == 0.0 || l2 == 0.0) return o;

    // RINEX LLI bit 0: lost lock between the previous and current epoch.
    constexpr int LLI_LOSS_OF_LOCK = 0x1;
    o.lliSlip = ((lli1 | lli2) & LLI_LOSS_OF_LOCK) != 0;

    const double alpha = (system == GnssSystem::GPS) ? GPS_ALPHA : GAL_ALPHA;
    const double beta  = (system == GnssSystem::GPS) ? GPS_BETA  : GAL_BETA;

    const double p_if_raw = alpha * p1 - beta * p2;
    const double corr     = osbCorrection(system, satObs.prn, codeL1, codeL2);

    o.ifCode  = p_if_raw + corr;
    o.ifPhase = alpha * l1 - beta * l2;
    o.gfObs   = l1 - l2;
    o.valid   = true;

    return o;
}

// =============================================================================
//  buildObservations
// =============================================================================

std::vector<PppObservation> PppSolver::buildObservations(
    const ObsEpoch& epoch, const std::array<double, 3>& rcv,
    const SessionContext& ctx, PhaseWindup* windup) const
{
    const auto [rx, ry, rz] = rcv;

    // Solid Earth tide: the antenna is displaced from its conventional
    // (tide-free) position by up to ~0.3 m with a semi-diurnal period.
    // The displacement is the same for all satellites of the epoch.
    std::array<double, 3> tideDisp{0.0, 0.0, 0.0};
    if (m_cfg.solidTides)
        tideDisp = SolidTidesModel::displacement({rx, ry, rz},
                                                 epoch.time.week,
                                                 epoch.time.sow);

    std::vector<PppObservation> pppObs;
    pppObs.reserve(epoch.satellites.size());

    for (const auto& satObs : epoch.satellites) {
        if (!isEnabled(satObs.system)) continue;

        PppObservation o = formIfObs(satObs, satObs.system);
        if (!o.valid) continue;

        SatState sat;
        std::array<double, 3> rot{};
        GpsTime txTime;
        if (!satAtTransmission(satObs.system, satObs.prn, epoch.time,
                               o.ifCode, {rx, ry, rz}, sat, rot, txTime))
            continue;
        o.satX    = rot[0]; o.satY = rot[1]; o.satZ = rot[2];
        o.satClkM = sat.clkBias * SPEED_OF_LIGHT;

        if (std::abs(o.satClkM) > 300000.0) continue;

        // Relativistic path range correction: Delta_rel = -2*r.v/c^2 [s]
        // c*Delta_rel [m] applied to both code and phase (ESA TM-23 eq 5.15).
        // Note: IGS CLK includes clock eccentricity dtr; this is the
        // separate geometric path correction (~-1 m, satellite-dependent).
        {
            const auto satVelRel = m_orbit->velocity(
                satObs.system, satObs.prn, txTime);
            const double r_dot_v = sat.x * satVelRel[0]
                                 + sat.y * satVelRel[1]
                                 + sat.z * satVelRel[2];
            const double deltaRelM = -2.0 * r_dot_v / SPEED_OF_LIGHT;
            o.ifCode  += deltaRelM;
            o.ifPhase += deltaRelM;
        }

        double elDeg = 0.0, azDeg = 0.0;
        SatVisibility::ecefToElevAzim({o.satX, o.satY, o.satZ},
                                       {rx, ry, rz}, elDeg, azDeg);
        if (elDeg < m_cfg.elevMaskDeg) continue;
        o.elevation = elDeg * (std::numbers::pi / 180.0);

        // Satellite PCO: SP3 CoM -> APC.
        if (m_cfg.pcoPcv) {
            const double pco = satPcoCorrection(satObs.system, satObs.prn,
                                                txTime, rot, {rx, ry, rz});
            o.ifCode  -= pco;
            o.ifPhase -= pco;
        }

        // Troposphere: NMF split.
        o.tropoZhdM = ctx.zhdZen * NiellMappingFunction::hydrostatic(
            ctx.latRad, ctx.hM, ctx.doy, o.elevation);
        o.mfWet = NiellMappingFunction::wet(ctx.latRad, o.elevation);
        if (m_cfg.filter.gradients) {
            const double mf = gradientMapping(o.elevation);
            const double az = azDeg * (std::numbers::pi / 180.0);
            o.mfNorth = mf * std::cos(az);
            o.mfEast  = mf * std::sin(az);
        }

        // Receiver PCO: ARP -> APC.
        if (m_cfg.pcoPcv) {
            const double pco = rcvAntCorrection(ctx.rcvAnt, satObs.system,
                                                rot, {rx, ry, rz});
            o.ifCode  -= pco;
            o.ifPhase -= pco;
        }

        // Solid tide: range to the displaced antenna is
        // rho - dot(d, e_los); add dot(d, e_los) to move the observation
        // back to the conventional position the filter estimates.
        if (m_cfg.solidTides) {
            const double lx = o.satX - rx, ly = o.satY - ry, lz = o.satZ - rz;
            const double ln = std::sqrt(lx*lx + ly*ly + lz*lz);
            const double proj = (tideDisp[0]*lx + tideDisp[1]*ly
                               + tideDisp[2]*lz) / ln;
            o.ifCode  += proj;
            o.ifPhase += proj;
        }

        // Phase windup.
        if (m_cfg.phaseWindup && windup) {
            const auto satVel = m_orbit->velocity(
                satObs.system, satObs.prn, txTime);
            const double cycles = windup->compute(
                satObs.system, satObs.prn,
                {o.satX, o.satY, o.satZ}, satVel,
                {rx, ry, rz},
                epoch.time.week, epoch.time.sow);
            const double lambdaNl =
                (satObs.system == GnssSystem::GALILEO)
                ? GAL_LAMBDA_NL : GPS_LAMBDA_NL;
            o.phaseWindupM = cycles * lambdaNl;
        }

        pppObs.push_back(std::move(o));
    }

    return pppObs;
}

// =============================================================================
//  solveAll
// =============================================================================

std::vector<PppResult> PppSolver::solveAll(
    const ObsFile&    obs,
    const NavFile&    /*nav*/,
    const GnssConfig& /*gnssCfg*/) const
{
    if (obs.epochs.empty())
        throw DataException("PppSolver: the OBS file has no epochs.");
    if (m_cfg.kinematic) return solveKinematic(obs);

    const loki::math::Ellipsoid wgs84 =
        loki::math::makeEllipsoid(loki::math::EllipsoidModel::WGS84);

    // The filter estimates the Antenna Reference Point (ARP). The OBS header
    // gives the ARP eccentricity w.r.t. the marker as H/E/N [m] in the local
    // geodetic frame; results are reported back at the marker.
    const Eigen::Vector3d marker{obs.receiver.approxX, obs.receiver.approxY, obs.receiver.approxZ};
    const auto            gMkr = loki::geodesy::ecef2geod({marker.x(), marker.y(), marker.z()}, wgs84);
    const Eigen::Vector3d arpEcc = loki::geodesy::ecefEnuRotMat(gMkr.lat, gMkr.lon).transpose()
        * Eigen::Vector3d{obs.receiver.antDeltaE, obs.receiver.antDeltaN, obs.receiver.antDeltaH};

    std::vector<PppResult> results = runStatic(obs, marker + arpEcc, false, 0.0);
    if (m_cfg.smoothed) {
        // Position known by all data of the session.
        const auto last = std::find_if(results.rbegin(), results.rend(), [](const PppResult& r) { return r.valid; });
        if (last == results.rend()) throw DataException("PppSolver: no epoch has enough satellites.");
        const Eigen::Vector3d arp{last->x, last->y, last->z};
        constexpr double      HELD_SIGMA_M = 0.005;
        results = combineRuns(runStatic(obs, arp, false, HELD_SIGMA_M), runStatic(obs, arp, true, HELD_SIGMA_M));
    }
    for (PppResult& r : results) {
        if (!r.valid) continue;
        r.x -= arpEcc.x();
        r.y -= arpEcc.y();
        r.z -= arpEcc.z();
    }
    LOKI_INFO("PppSolver: processed " + std::to_string(obs.epochs.size()) + " epochs, "
              + std::to_string(results.size()) + " results.");
    return results;
}

std::vector<PppResult> PppSolver::runStatic(const ObsFile& obs, const Eigen::Vector3d& arp,
                                            bool backward, double heldSigmaM) const
{
    using SatKey = std::pair<GnssSystem, int>;
    const std::size_t      nEp = obs.epochs.size();
    std::vector<PppResult> results(nEp);

    const double approxX = arp.x();
    const double approxY = arp.y();
    const double approxZ = arp.z();
    const loki::math::Ellipsoid wgs84 =
        loki::math::makeEllipsoid(loki::math::EllipsoidModel::WGS84);

    const loki::geodesy::EcefPoint ep0{approxX, approxY, approxZ};
    const auto   geod0  = loki::geodesy::ecef2geod(ep0, wgs84);
    const double latRad = geod0.lat * (std::numbers::pi / 180.0);
    const double hM     = geod0.h;

    // Day of year from first epoch.
    const int doy = dayOfYear(obs.epochs.front().time);

    const double zhd_zen    = zenithHydrostatic(latRad, hM);
    const double zwet_prior = SaastamoinenModel::zwd(hM);

    LOKI_INFO("PppSolver: lat=" + std::to_string(geod0.lat)
              + " deg  h=" + std::to_string(hM)
              + " m  ZHD=" + std::to_string(zhd_zen)
              + " m  ZWD_prior=" + std::to_string(zwet_prior)
              + " m  OSB_records=" + std::to_string(m_osb.records.size())
              + "  ANTEX_entries=" + std::to_string(m_antex.antennas.size())
              + "  antDeltaH=" + std::to_string(obs.receiver.antDeltaH) + " m");

    // -------------------------------------------------------------------------
    //  Clock bootstrap: median of IF code clock samples from the first epoch.
    //  Gives the filter a good clock prior so that the large clock
    //  uncertainty does not corrupt ZWD.
    // -------------------------------------------------------------------------
    double bsX = approxX, bsY = approxY, bsZ = approxZ, bsClk = 0.0;
    {
        // Robust median clock bootstrap from first epoch.
        // Position held at approxXYZ -- WLS was corrupted by G16/G26 outliers.
        const auto& epoch0 = backward ? obs.epochs.back() : obs.epochs.front();
        // The receiver clock refers to GPS; without GPS it refers to Galileo.
        const GnssSystem clkRefSys = isEnabled(GnssSystem::GPS) ? GnssSystem::GPS
                                                                : GnssSystem::GALILEO;
        std::vector<double> clkSamples;
        clkSamples.reserve(epoch0.satellites.size());
        for (const auto& satObs : epoch0.satellites) {
            if (satObs.system != clkRefSys) continue;
            PppObservation o = formIfObs(satObs, satObs.system);
            if (!o.valid) continue;
            SatState sat;
            std::array<double, 3> rot{};
            GpsTime txTime;
            if (!satAtTransmission(satObs.system, satObs.prn, epoch0.time,
                                   o.ifCode, {bsX, bsY, bsZ}, sat, rot, txTime))
                continue;
            if (std::abs(sat.clkBias * SPEED_OF_LIGHT) > 300000.0) continue;
            double elDeg = 0.0, azDeg = 0.0;
            SatVisibility::ecefToElevAzim({rot[0], rot[1], rot[2]}, {bsX, bsY, bsZ}, elDeg, azDeg);
            if (elDeg < m_cfg.elevMaskDeg) continue;
            const double elRad = elDeg * (std::numbers::pi / 180.0);
            const double tropoSl = (zhd_zen + zwet_prior) / std::sin(elRad);
            const double ddx = rot[0]-bsX, ddy = rot[1]-bsY, ddz = rot[2]-bsZ;
            const double rho = std::sqrt(ddx*ddx + ddy*ddy + ddz*ddz);
            clkSamples.push_back(o.ifCode + sat.clkBias*SPEED_OF_LIGHT - tropoSl - rho);
        }
        if (!clkSamples.empty()) {
            std::sort(clkSamples.begin(), clkSamples.end());
            bsClk = clkSamples[clkSamples.size() / 2];
        }
        LOKI_INFO("PppSolver bootstrap: clk=" + std::to_string(bsClk)
                  + " m  (median of " + std::to_string(clkSamples.size()) + " "
                  + (clkRefSys == GnssSystem::GPS ? "GPS" : "GAL") + " sats)");
    }

    const AntennaCalib* rcvAnt = findReceiverAntenna(obs.receiver.antennaType);
    if (m_cfg.pcoPcv) {
        LOKI_INFO("PppSolver: receiver antenna '" + obs.receiver.antennaType
                  + "' -> " + (rcvAnt ? "'" + rcvAnt->antennaType + "'"
                                      : std::string("not in ANTEX, PCO not applied"))
                  + ", satellite antennas indexed: "
                  + std::to_string(m_satAntenna.size()));
    }

    const SessionContext ctx{zhd_zen, latRad, hM, doy, rcvAnt};

    PppFilter filter(m_cfg.filter);
    filter.init(bsX, bsY, bsZ, zwet_prior);
    filter.initClock(bsClk);
    if (heldSigmaM > 0.0) filter.constrainPosition(heldSigmaM);

    PhaseWindup phaseWindup;
    double prevEpochSec = -1.0;
    std::set<SatKey> slipCarry;     // backward run: slips flagged at the epoch before

    for (std::size_t n = 0; n < nEp; ++n) {
        const std::size_t k = backward ? nEp - 1 - n : n;
        const ObsEpoch& epoch  = obs.epochs[k];
        PppResult&      result = results[k];
        result.time = epoch.time;

        const double epochSec = epoch.time.totalSeconds();
        const double dt = (prevEpochSec > 0.0)
            ? std::abs(epochSec - prevEpochSec) : obs.interval;
        prevEpochSec = epochSec;

        if (dt > 0.0 && dt < 3600.0)
            filter.timeUpdate(dt);

        double rx, ry, rz;
        filter.position(rx, ry, rz);

        std::vector<PppObservation> pppObs =
            buildObservations(epoch, {rx, ry, rz}, ctx, &phaseWindup);
        if (backward) {
            // Loss-of-lock flags refer to the interval before the epoch, so the
            // backward run applies the flags of epoch k at epoch k-1.
            std::set<SatKey> slips;
            slips.swap(slipCarry);
            for (auto& o : pppObs) {
                if (o.lliSlip) slipCarry.insert({o.system, o.prn});
                o.lliSlip = slips.count({o.system, o.prn}) > 0;
            }
        }

        if (static_cast<int>(pppObs.size()) < 4) continue;

        // Kalman update: pass residuals collector into filter.
        std::vector<PppSatResidual> resVec;
        const bool converged = filter.measurementUpdate(pppObs, &resVec);

        filter.position(result.x, result.y, result.z);
        filter.positionSigma(result.sigmaXm, result.sigmaYm, result.sigmaZm);
        result.posCov = filter.positionCovariance();

        result.clkBiasM  = filter.clockBiasM();
        result.sigmaClkM = filter.clkSigmaM();
        result.ztdWetM   = filter.ztdWetM();
        result.sigmaZtdM = filter.ztdSigmaM();
        result.ztdTotalM = zhd_zen + result.ztdWetM;
        result.gradientM      = filter.gradients();
        result.sigmaGradientM = filter.gradientSigmas();
        result.isbGalM   = filter.isbGalM();
        result.nSats     = static_cast<int>(pppObs.size());
        result.valid     = true;
        result.converged = converged;
        result.satResiduals = std::move(resVec);
    }

    LOKI_INFO("PppSolver: outlier screening rejected "
              + std::to_string(filter.rejectedCount()) + " observation rows");
    return results;
}

// =============================================================================
//  Kinematic mode
// =============================================================================

void PppSolver::updateContext(SessionContext& ctx, const std::array<double, 3>& rcv) const
{
    const auto g = loki::geodesy::ecef2geod(
        {rcv[0], rcv[1], rcv[2]},
        loki::math::makeEllipsoid(loki::math::EllipsoidModel::WGS84));
    ctx.latRad = g.lat * (std::numbers::pi / 180.0);
    ctx.hM     = g.h;
    ctx.zhdZen = zenithHydrostatic(ctx.latRad, ctx.hM);
}

double PppSolver::zenithHydrostatic(double latRad, double hM) const
{
    return m_cfg.pressureHpa > 0.0 ? SaastamoinenModel::zhdFromPressure(m_cfg.pressureHpa, latRad, hM)
                                   : SaastamoinenModel::zhd(latRad, hM);
}

PppSolver::CodeFix PppSolver::solveCode(const ObsEpoch&              epoch,
                                        const std::array<double, 3>& start,
                                        double                       zwd,
                                        const SessionContext&        ctx) const
{
    constexpr int    MAX_ITER      = 15;
    constexpr double COARSE_STOP_M = 10.0;
    constexpr double FINE_STOP_M   = 0.01;
    constexpr double SIGMA_CODE_M  = 1.0;    // zenith sigma of the IF code
    constexpr double MAX_RES_SIGMA = 5.0;

    CodeFix fix;
    std::array<double, 3> pos = start;

    // One Gauss-Newton step; returns false when the geometry is singular.
    // Unknowns: X, Y, Z, clock and, with two systems, the Galileo offset.
    struct Row { PppObservation o; double sigma{1.0}; double tropo{0.0}; };
    Eigen::VectorXd res;
    double clk = 0.0;
    const auto step = [&](const std::vector<Row>& rows, double& shift) -> bool {
        bool gps = false, gal = false;
        for (const auto& r : rows)
            (r.o.system == GnssSystem::GALILEO ? gal : gps) = true;
        const int nx = (gps && gal) ? 5 : 4;
        const int m  = static_cast<int>(rows.size());
        if (m < nx) return false;
        Eigen::MatrixXd A = Eigen::MatrixXd::Zero(m, nx);
        Eigen::VectorXd y(m);
        for (int i = 0; i < m; ++i) {
            const auto& r = rows[static_cast<std::size_t>(i)];
            const Eigen::Vector3d d{r.o.satX - pos[0], r.o.satY - pos[1],
                                    r.o.satZ - pos[2]};
            const double rho = d.norm();
            A.row(i).head<3>() = -d.transpose() / rho / r.sigma;
            A(i, 3) = 1.0 / r.sigma;
            if (nx == 5 && r.o.system == GnssSystem::GALILEO) A(i, 4) = 1.0 / r.sigma;
            y(i) = (r.o.ifCode - rho + r.o.satClkM - r.tropo) / r.sigma;
        }
        const Eigen::ColPivHouseholderQR<Eigen::MatrixXd> qr(A);
        if (qr.rank() < nx) return false;
        const Eigen::VectorXd dx = qr.solve(y);
        if (!dx.allFinite()) return false;
        res   = y - A * dx;
        clk   = dx(3);
        shift = dx.head<3>().norm();
        for (int i = 0; i < 3; ++i) pos[static_cast<std::size_t>(i)] += dx(i);
        return true;
    };

    // Coarse pass: no elevation mask and no troposphere, because both need a
    // position on the Earth surface.
    bool coarseOk = false;
    for (int it = 0; it < MAX_ITER; ++it) {
        std::vector<Row> rows;
        for (const auto& so : epoch.satellites) {
            if (!isEnabled(so.system)) continue;
            Row r;
            r.o = formIfObs(so, so.system);
            if (!r.o.valid) continue;
            SatState sat;
            std::array<double, 3> rot{};
            GpsTime tx;
            if (!satAtTransmission(so.system, so.prn, epoch.time, r.o.ifCode,
                                   pos, sat, rot, tx)) continue;
            r.o.satX = rot[0]; r.o.satY = rot[1]; r.o.satZ = rot[2];
            r.o.satClkM = sat.clkBias * SPEED_OF_LIGHT;
            rows.push_back(std::move(r));
        }
        double shift = 0.0;
        if (!step(rows, shift)) return fix;
        if (shift < COARSE_STOP_M) { coarseOk = true; break; }
    }
    if (!coarseOk) return fix;

    std::set<std::pair<GnssSystem, int>> excluded;
    SessionContext local = ctx;
    for (int it = 0; it < MAX_ITER; ++it) {
        updateContext(local, pos);
        std::vector<Row> rows;
        for (auto& o : buildObservations(epoch, pos, local, nullptr)) {
            if (excluded.count({o.system, o.prn}) > 0) continue;
            Row r;
            r.sigma = SIGMA_CODE_M / std::sin(o.elevation);
            r.tropo = o.tropoZhdM + zwd * o.mfWet;
            r.o     = std::move(o);
            rows.push_back(std::move(r));
        }
        double shift = 0.0;
        if (!step(rows, shift)) return fix;
        if (shift > FINE_STOP_M) continue;

        Eigen::Index worst = 0;
        if (res.cwiseAbs().maxCoeff(&worst) > MAX_RES_SIGMA) {
            const auto& o = rows[static_cast<std::size_t>(worst)].o;
            excluded.insert({o.system, o.prn});
            continue;
        }
        fix = {true, pos[0], pos[1], pos[2], clk};
        break;
    }
    return fix;
}

std::vector<PppResult> PppSolver::runKinematic(const ObsFile& obs, bool backward) const
{
    using SatKey = std::pair<GnssSystem, int>;
    constexpr double CLOCK_JUMP_M = 1.0e3;  // larger offset from the code clock = jump
    constexpr int    MIN_SATS     = 4;

    const std::size_t nEp = obs.epochs.size();
    std::vector<PppResult> results(nEp);

    // Nominal interval: header value or the median epoch difference.
    double nominalDt = obs.interval;
    if (nominalDt <= 0.0 && nEp > 1) {
        std::vector<double> d;
        d.reserve(nEp - 1);
        for (std::size_t i = 1; i < nEp; ++i)
            d.push_back(obs.epochs[i].time.totalSeconds()
                        - obs.epochs[i - 1].time.totalSeconds());
        std::nth_element(d.begin(), d.begin() + static_cast<std::ptrdiff_t>(d.size() / 2), d.end());
        nominalDt = d[d.size() / 2];
    }
    const double maxGap = std::max(m_cfg.maxGapS, 1.5 * nominalDt);

    SessionContext ctx;
    ctx.doy    = dayOfYear(obs.epochs.front().time);
    ctx.rcvAnt = findReceiverAntenna(obs.receiver.antennaType);

    PppFilterConfig fcfg = m_cfg.filter;
    fcfg.kinematic = true;
    PppFilter   filter(fcfg);
    PhaseWindup windup;

    bool   started     = false;
    bool   needRestart = true;
    double prevSec = 0.0, lastValidSec = 0.0;
    int    nRestarts = 0;
    std::array<double, 3> pos{obs.receiver.approxX, obs.receiver.approxY,
                              obs.receiver.approxZ};
    std::set<SatKey> slipCarry;       // backward run: slips flagged at epoch k
    bool             slipAll = false; // break the arc between k-1 and k

    for (std::size_t n = 0; n < nEp; ++n) {
        const std::size_t k = backward ? nEp - 1 - n : n;
        const ObsEpoch& epoch = obs.epochs[k];
        PppResult& result = results[k];
        result.time = epoch.time;

        const double tSec = epoch.time.totalSeconds();
        const double dt   = (n > 0) ? tSec - prevSec : 0.0;
        prevSec = tSec;
        if (started) {
            if (std::abs(dt) > maxGap) {
                filter.resetAllAmbiguities();
                needRestart = true;
            }
            if (std::abs(tSec - lastValidSec) > maxGap) needRestart = true;
            filter.timeUpdate(dt);
        }

        // Loss-of-lock flags refer to the interval before the epoch, so the
        // backward run applies the flags of epoch k at epoch k-1.
        std::set<SatKey> slips;
        bool allSlip = false;
        if (backward) {
            slips.swap(slipCarry);
            std::swap(allSlip, slipAll);
            slipAll = (epoch.epochFlag == 1);
        } else {
            allSlip = (epoch.epochFlag == 1);
        }

        if (needRestart) {
            const double zwd = started ? filter.ztdWetM() : SaastamoinenModel::zwd(ctx.hM);
            const CodeFix fix = solveCode(epoch, pos, zwd, ctx);
            if (fix.valid) {
                pos = {fix.x, fix.y, fix.z};
                updateContext(ctx, pos);
                if (!started) {
                    filter.init(fix.x, fix.y, fix.z, SaastamoinenModel::zwd(ctx.hM));
                    started = true;
                }
                filter.restartPosition(fix.x, fix.y, fix.z);
                filter.restartClock(fix.clkM);
                needRestart  = false;
                lastValidSec = tSec;
                ++nRestarts;
            }
        }
        const bool usable = started && !needRestart;
        if (usable) {
            filter.position(pos[0], pos[1], pos[2]);
            updateContext(ctx, pos);
        }

        std::vector<PppObservation> pppObs;
        if (usable) pppObs = buildObservations(epoch, pos, ctx, &windup);
        bool hasGps = false, hasGal = false;
        for (auto& o : pppObs) {
            if (backward) {
                if (o.lliSlip) slipCarry.insert({o.system, o.prn});
                o.lliSlip = false;
            }
            o.lliSlip = o.lliSlip || allSlip || slips.count({o.system, o.prn}) > 0;
            (o.system == GnssSystem::GALILEO ? hasGal : hasGps) = true;
        }

        if (pppObs.empty()) {
            if (started) filter.pruneAbsentSatellites(pppObs);
            continue;
        }

        // Receiver clock jump (e.g. 1 ms steering): the median code clock is
        // far from the predicted one.
        {
            const GnssSystem ref = hasGps ? GnssSystem::GPS : GnssSystem::GALILEO;
            std::vector<double> c;
            for (const auto& o : pppObs) {
                if (o.system != ref) continue;
                const double rho = std::hypot(o.satX - pos[0], o.satY - pos[1], o.satZ - pos[2]);
                c.push_back(o.ifCode - rho + o.satClkM - o.tropoZhdM
                            - filter.ztdWetM() * o.mfWet);
            }
            std::nth_element(c.begin(), c.begin() + static_cast<std::ptrdiff_t>(c.size() / 2), c.end());
            const double med = c[c.size() / 2];
            if (std::abs(med - filter.clockBiasM()) > CLOCK_JUMP_M) filter.restartClock(med);
        }

        const int rejectedBefore = filter.rejectedCount();
        std::vector<PppSatResidual> resVec;
        const bool converged = filter.measurementUpdate(pppObs, &resVec);
        const int nSats    = static_cast<int>(pppObs.size());
        const int rejected = filter.rejectedCount() - rejectedBefore;

        if (nSats < MIN_SATS + (hasGps && hasGal ? 1 : 0)) continue;
        if (rejected > nSats) {
            // More than half of the rows rejected: the prediction is wrong.
            filter.resetAllAmbiguities();
            needRestart = true;
            continue;
        }

        Eigen::Vector3d p;
        filter.position(p(0), p(1), p(2));
        const Eigen::Vector3d v = filter.velocity();
        // The state refers to the true time t_tag - clk / c; move it to the tag.
        const double clkM = filter.clockBiasM();
        p += v * (clkM / SPEED_OF_LIGHT);

        const auto g = loki::geodesy::ecef2geod(
            {p(0), p(1), p(2)},
            loki::math::makeEllipsoid(loki::math::EllipsoidModel::WGS84));
        const Eigen::Matrix3d R = loki::geodesy::ecefEnuRotMat(g.lat, g.lon);
        p -= R.transpose() * Eigen::Vector3d{obs.receiver.antDeltaE,
                                             obs.receiver.antDeltaN,
                                             obs.receiver.antDeltaH};
        const Eigen::Vector3d vEnu = R * v;

        result.x = p(0); result.y = p(1); result.z = p(2);
        result.posCov = filter.positionCovariance();
        filter.positionSigma(result.sigmaXm, result.sigmaYm, result.sigmaZm);
        result.hasVelocity = true;
        result.velE = vEnu(0); result.velN = vEnu(1); result.velU = vEnu(2);
        result.sigmaVelMs = std::sqrt(filter.velocityCovariance().trace());
        result.clkBiasM   = clkM;
        result.sigmaClkM  = filter.clkSigmaM();
        result.ztdWetM    = filter.ztdWetM();
        result.sigmaZtdM  = filter.ztdSigmaM();
        result.ztdTotalM  = ctx.zhdZen + result.ztdWetM;
        result.isbGalM    = filter.isbGalM();
        result.nSats      = nSats;
        result.valid      = true;
        result.converged  = converged;
        result.satResiduals = std::move(resVec);
        lastValidSec = tSec;
    }

    LOKI_INFO(std::string("PppSolver: kinematic ") + (backward ? "backward" : "forward")
              + " run: " + std::to_string(nRestarts) + " position starts, "
              + std::to_string(filter.rejectedCount()) + " observation rows rejected");
    return results;
}

std::vector<PppResult> PppSolver::combineRuns(const std::vector<PppResult>& fwd,
                                              const std::vector<PppResult>& bwd)
{
    std::vector<PppResult> out = fwd;
    for (std::size_t i = 0; i < out.size(); ++i) {
        const PppResult& f = fwd[i];
        const PppResult& b = bwd[i];
        if (!b.valid) continue;
        if (!f.valid) { out[i] = b; continue; }

        PppResult& r = out[i];
        const Eigen::Matrix3d wf = f.posCov.inverse();
        const Eigen::Matrix3d wb = b.posCov.inverse();
        r.posCov = (wf + wb).inverse();
        const Eigen::Vector3d p = r.posCov * (wf * Eigen::Vector3d{f.x, f.y, f.z}
                                              + wb * Eigen::Vector3d{b.x, b.y, b.z});
        r.x = p(0); r.y = p(1); r.z = p(2);
        r.sigmaXm = std::sqrt(r.posCov(0, 0));
        r.sigmaYm = std::sqrt(r.posCov(1, 1));
        r.sigmaZm = std::sqrt(r.posCov(2, 2));

        const auto merge = [](double a, double sa, double c, double sc, double& s) {
            const double wa = 1.0 / (sa * sa), wc = 1.0 / (sc * sc);
            s = std::sqrt(1.0 / (wa + wc));
            return (a * wa + c * wc) / (wa + wc);
        };
        double sv = 0.0;
        if (f.hasVelocity && b.hasVelocity) {
            r.velE = merge(f.velE, f.sigmaVelMs, b.velE, b.sigmaVelMs, sv);
            r.velN = merge(f.velN, f.sigmaVelMs, b.velN, b.sigmaVelMs, sv);
            r.velU = merge(f.velU, f.sigmaVelMs, b.velU, b.sigmaVelMs, sv);
        }
        r.sigmaVelMs = sv;
        const double zhd = f.ztdTotalM - f.ztdWetM;
        r.clkBiasM  = merge(f.clkBiasM, f.sigmaClkM, b.clkBiasM, b.sigmaClkM, r.sigmaClkM);
        r.ztdWetM   = merge(f.ztdWetM, f.sigmaZtdM, b.ztdWetM, b.sigmaZtdM, r.sigmaZtdM);
        r.ztdTotalM = zhd + r.ztdWetM;
        if (f.sigmaGradientM.minCoeff() > 0.0 && b.sigmaGradientM.minCoeff() > 0.0)
            for (Eigen::Index k = 0; k < 2; ++k)
                r.gradientM(k) = merge(f.gradientM(k), f.sigmaGradientM(k), b.gradientM(k), b.sigmaGradientM(k),
                                       r.sigmaGradientM(k));
        r.converged = f.converged || b.converged;
        if (b.posCov.trace() < f.posCov.trace()) r.satResiduals = b.satResiduals;
        r.fwdBwdDiffM = (Eigen::Vector3d{f.x, f.y, f.z}
                         - Eigen::Vector3d{b.x, b.y, b.z}).norm();
        r.bothConverged = f.converged && b.converged;
    }
    return out;
}

std::vector<PppResult> PppSolver::solveKinematic(const ObsFile& obs) const
{
    LOKI_INFO("PppSolver: kinematic mode, "
              + std::string(m_cfg.combined ? "forward + backward" : "forward only")
              + ", OSB_records=" + std::to_string(m_osb.records.size()));
    if (m_cfg.pcoPcv && !findReceiverAntenna(obs.receiver.antennaType))
        LOKI_WARNING("PppSolver: receiver antenna '" + obs.receiver.antennaType
                     + "' is not in ANTEX -- the solution refers to its phase centre.");

    std::vector<PppResult> fwd = runKinematic(obs, false);
    if (!m_cfg.combined) return fwd;
    return combineRuns(fwd, runKinematic(obs, true));
}
