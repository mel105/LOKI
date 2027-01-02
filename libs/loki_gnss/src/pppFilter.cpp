#include <loki/gnss/pppFilter.hpp>
#include <loki/core/exceptions.hpp>
#include <loki/core/logger.hpp>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <set>

using namespace loki;
using namespace loki::gnss;

// =============================================================================
//  Constructor
// =============================================================================

PppFilter::PppFilter(Config cfg)
    : m_cfg(cfg)
{}

// =============================================================================
//  init
// =============================================================================

void PppFilter::init(double approxX, double approxY, double approxZ,
                     double ztdPrior)
{
    m_x = Eigen::VectorXd::Zero(baseDim());
    m_x(0) = approxX;
    m_x(1) = approxY;
    m_x(2) = approxZ;
    m_x(3) = 0.0;
    m_x(4) = ztdPrior;
    m_ztdPrior = ztdPrior;

    m_P = Eigen::MatrixXd::Zero(baseDim(), baseDim());
    m_P(0,0) = m_cfg.p0Pos;
    m_P(1,1) = m_cfg.p0Pos;
    m_P(2,2) = m_cfg.p0Pos;
    m_P(3,3) = m_cfg.p0Clk;
    // ZWD initial variance from config (sigma ~0.5 m by default).
    // This allows the filter to move away from the Saastamoinen prior
    // and estimate the true ZWD from phase observations.
    m_P(4,4) = m_cfg.p0Ztd;
    if (m_cfg.kinematic)
        for (int i = VEL_IDX; i < VEL_IDX + 3; ++i) m_P(i,i) = m_cfg.p0Vel;
    if (m_cfg.gradients)
        for (int i = gradIdx(); i < gradIdx() + 2; ++i) m_P(i,i) = m_cfg.p0Grad;
    m_lastDt = 0.0;

    m_isbGalIdx        = -1;
    m_epochCount       = 0;
    m_convergenceStreak = 0;
    m_ambIdx.clear();
    m_prevGf.clear();
    m_pendingReset.clear();
    m_rejectedCount = 0;
    m_satAbsentCount.clear();
    m_initialised = true;
    m_converged   = false;
    m_prevX = approxX;
    m_prevY = approxY;
    m_prevZ = approxZ;
}

// =============================================================================
//  initClock
// =============================================================================

void PppFilter::initClock(double clkM)
{
    if (!m_initialised) return;
    m_x(3)   = clkM;
    // Bootstrap gives ~1 m accuracy on clock; 100 m^2 is a conservative
    // but adequate initial variance.
    m_P(3,3) = 100.0 * 100.0;
}

// =============================================================================
//  Restarts (kinematic mode)
// =============================================================================

void PppFilter::decorrelate(int i, double variance)
{
    m_P.row(i).setZero();
    m_P.col(i).setZero();
    m_P(i,i) = variance;
}

void PppFilter::restartPosition(double x, double y, double z)
{
    if (!m_initialised) return;
    m_x(0) = x;
    m_x(1) = y;
    m_x(2) = z;
    for (int i = 0; i < 3; ++i) decorrelate(i, m_cfg.p0Pos);
    if (m_cfg.kinematic) {
        for (int i = VEL_IDX; i < VEL_IDX + 3; ++i) {
            m_x(i) = 0.0;
            decorrelate(i, m_cfg.p0Vel);
        }
    }
    m_converged         = false;
    m_convergenceStreak = 0;
}

void PppFilter::constrainPosition(double sigmaM)
{
    if (!m_initialised) return;
    for (int i = 0; i < 3; ++i) decorrelate(i, sigmaM * sigmaM);
}

void PppFilter::restartClock(double clkM)
{
    if (!m_initialised) return;
    m_x(3) = clkM;
    decorrelate(3, 100.0 * 100.0);
}

void PppFilter::resetAllAmbiguities()
{
    while (!m_ambIdx.empty()) {
        const SatKey key = m_ambIdx.begin()->first;
        removeAmbiguity(key.first, key.second);
    }
    m_prevGf.clear();
    m_satAbsentCount.clear();
    m_pendingReset.clear();
}

// =============================================================================
//  reset
// =============================================================================

void PppFilter::reset()
{
    m_x = Eigen::VectorXd{};
    m_P = Eigen::MatrixXd{};
    m_isbGalIdx         = -1;
    m_epochCount        = 0;
    m_convergenceStreak = 0;
    m_ambIdx.clear();
    m_prevGf.clear();
    m_pendingReset.clear();
    m_rejectedCount = 0;
    m_satAbsentCount.clear();
    m_initialised = false;
    m_converged   = false;
}

// =============================================================================
//  timeUpdate
// =============================================================================

void PppFilter::timeUpdate(double dtSigned)
{
    if (!m_initialised) return;
    const int    n  = static_cast<int>(m_x.size());
    const double dt = std::abs(dtSigned);
    m_lastDt = dt;

    if (m_cfg.kinematic) {
        // Constant velocity: pos += v * dt, P = F P F^T + Q.
        m_x.head<3>() += dtSigned * m_x.segment<3>(VEL_IDX);
        m_P.topRows(3)  += dtSigned * m_P.middleRows(VEL_IDX, 3).eval();
        m_P.leftCols(3) += dtSigned * m_P.middleCols(VEL_IDX, 3).eval();

        const double q = m_cfg.qVel;
        for (int i = 0; i < 3; ++i) {
            const int v = VEL_IDX + i;
            m_P(i,i) += q * dt * dt * dt / 3.0;
            m_P(v,v) += q * dt;
            m_P(i,v) += q * dt * dtSigned / 2.0;
            m_P(v,i) += q * dt * dtSigned / 2.0;
        }
    }

    for (int i = 0; i < 3; ++i)
        m_P(i,i) += m_cfg.qPos * dt;

    m_P(3,3) += m_cfg.qClk * dt;
    m_P(4,4) += m_cfg.qZtd * dt;
    if (m_cfg.gradients)
        for (int i = gradIdx(); i < gradIdx() + 2; ++i) m_P(i,i) += m_cfg.qGrad * dt;

    if (m_isbGalIdx >= 0)
        m_P(m_isbGalIdx, m_isbGalIdx) += 1.0e-8 * dt;

    if (m_cfg.qAmb > 0.0) {
        for (int i = baseDim(); i < n; ++i) {
            if (i == m_isbGalIdx) continue;
            m_P(i,i) += m_cfg.qAmb * dt;
        }
    }
}

// =============================================================================
//  measurementUpdate
// =============================================================================

bool PppFilter::measurementUpdate(const std::vector<PppObservation>& obs,
                                   std::vector<PppSatResidual>*        residualsOut)
{
    if (!m_initialised)
        throw AlgorithmException(
            "PppFilter: call init() before measurementUpdate().");

    std::vector<const PppObservation*> valid;
    valid.reserve(obs.size());
    for (const auto& o : obs)
        if (o.valid) valid.push_back(&o);

    if (valid.empty()) return m_converged;

    ++m_epochCount;
    const bool withPhase = usePhase();

    // Cycle slip detection (phase only): geometry-free jump, receiver LLI
    // flag, or a phase outlier rejected in the previous epoch.
    if (withPhase) {
        for (const auto* o : valid) {
            const SatKey key{o->system, o->prn};
            const bool gfSlip  = detectCycleSlip(o->system, o->prn, o->gfObs, o->elevation);
            const bool pending = m_pendingReset.erase(key) > 0;
            if (gfSlip || o->lliSlip || pending)
                resetAmbiguity(o->system, o->prn);
        }
        pruneAbsentSatellites(obs);
    }

    // Galileo ISB.
    // An ISB is only observable when both GPS and Galileo are present;
    // in a Galileo-only solution the receiver clock absorbs it.
    bool isbAdded = false;
    {
        bool hasGps = false, hasGal = false;
        for (const auto* o : valid) {
            if (needsIsb(o->system)) hasGal = true;
            else                     hasGps = true;
        }
        if (hasGps && hasGal && m_isbGalIdx < 0) {
            ensureIsbGal();
            isbAdded = true;
        }
    }

    // Galileo ISB bootstrap: estimate ISB from median code prefit offset
    // (GAL - GPS) on first epoch when ISB state is added.
    // Uses code measurements only for robustness against phase ambiguity errors.
    // Runs only in the epoch in which the ISB state is added.
    if (isbAdded) {
        const double rx0 = m_x(0), ry0 = m_x(1), rz0 = m_x(2);
        std::vector<double> gpsPf, galPf;
        gpsPf.reserve(valid.size());
        galPf.reserve(valid.size());
        for (const auto* o : valid) {
            const double dx  = o->satX - rx0;
            const double dy  = o->satY - ry0;
            const double dz  = o->satZ - rz0;
            const double rho = std::sqrt(dx*dx + dy*dy + dz*dz);
            // Code prefit without clock (common to all): obs - (rho - satClk + tropo + ztd*mf)
            const double pf = o->ifCode
                            - (rho - o->satClkM + slantTropo(*o));
            if (needsIsb(o->system)) galPf.push_back(pf);
            else                     gpsPf.push_back(pf);
        }
        if (!gpsPf.empty() && !galPf.empty()) {
            std::sort(gpsPf.begin(), gpsPf.end());
            std::sort(galPf.begin(), galPf.end());
            const double medGps = gpsPf[gpsPf.size() / 2];
            const double medGal = galPf[galPf.size() / 2];
            m_x(m_isbGalIdx) = medGal - medGps;
        }
    }

    // Ambiguity bootstrap.
    // N = ifPhase - modeled_range using current filter state.
    // Near-zero initial phase residual prevents position/clock errors
    // from corrupting ZWD.
    if (withPhase) {
        const double rx0 = m_x(0);
        const double ry0 = m_x(1);
        const double rz0 = m_x(2);
        for (const auto* o : valid) {
            const double ddx = o->satX - rx0;
            const double ddy = o->satY - ry0;
            const double ddz = o->satZ - rz0;
            const double rho = std::sqrt(ddx*ddx + ddy*ddy + ddz*ddz);
            const int    iIsb   = needsIsb(o->system) ? m_isbGalIdx : -1;
            const double isbVal = (iIsb >= 0) ? m_x(iIsb) : 0.0;
            const double modeled = rho + m_x(3) + isbVal
                                 - o->satClkM
                                 + slantTropo(*o);
            const double bootstrapN = o->ifPhase - modeled - o->phaseWindupM;
            ensureAmbiguity(o->system, o->prn, bootstrapN);
        }
    }

    const int n          = static_cast<int>(m_x.size());
    const int rowsPerSat = withPhase ? 2 : 1;
    const int mSat       = static_cast<int>(valid.size()) * rowsPerSat;

    // ZWD soft constraint row: append only when sigmaZtdConstraint > 0.
    const bool useZtdConstraint = (m_cfg.sigmaZtdConstraint > 0.0);
    const int  m = mSat + (useZtdConstraint ? 1 : 0);

    Eigen::VectorXd y(m);
    Eigen::MatrixXd H = Eigen::MatrixXd::Zero(m, n);
    Eigen::MatrixXd R = Eigen::MatrixXd::Zero(m, m);

    const double rx = m_x(0);
    const double ry = m_x(1);
    const double rz = m_x(2);

    for (int i = 0; i < static_cast<int>(valid.size()); ++i) {
        const auto* o = valid[static_cast<std::size_t>(i)];

        const double ddx = o->satX - rx;
        const double ddy = o->satY - ry;
        const double ddz = o->satZ - rz;
        const double rho = std::sqrt(ddx*ddx + ddy*ddy + ddz*ddz);
        const double ux  = -ddx / rho;
        const double uy  = -ddy / rho;
        const double uz  = -ddz / rho;

        const int    iIsb   = needsIsb(o->system) ? m_isbGalIdx : -1;
        const double isbVal = (iIsb >= 0) ? m_x(iIsb) : 0.0;

        const double modeled = rho
                             + m_x(3)
                             + isbVal
                             - o->satClkM
                             + slantTropo(*o);

        // ---- Code row ----
        const int ic = i * rowsPerSat;
        H(ic, 0) = ux;
        H(ic, 1) = uy;
        H(ic, 2) = uz;
        H(ic, 3) = 1.0;
        H(ic, 4) = o->mfWet;
        if (m_cfg.gradients) {
            H(ic, gradIdx())     = o->mfNorth;
            H(ic, gradIdx() + 1) = o->mfEast;
        }
        if (iIsb >= 0) H(ic, iIsb) = 1.0;

        y(ic) = o->ifCode - modeled;

        const double sc = elevSigma(m_cfg.sigmaCodeM, o->elevation);
        R(ic, ic) = sc * sc;

        // ---- Phase row ----
        if (withPhase) {
            const int ip   = i * rowsPerSat + 1;
            const int iAmb = m_ambIdx.at({o->system, o->prn});

            H(ip, 0) = ux;
            H(ip, 1) = uy;
            H(ip, 2) = uz;
            H(ip, 3) = 1.0;
            H(ip, 4) = o->mfWet;
            if (m_cfg.gradients) {
                H(ip, gradIdx())     = o->mfNorth;
                H(ip, gradIdx() + 1) = o->mfEast;
            }
            if (iIsb >= 0) H(ip, iIsb) = 1.0;
            H(ip, iAmb) = 1.0;

            y(ip) = o->ifPhase - modeled - m_x(iAmb) - o->phaseWindupM;

            const double sp = elevSigma(m_cfg.sigmaPhaseM, o->elevation);
            R(ip, ip) = sp * sp;
        }
    }

    // Outliers are judged by the single-epoch noise, the update uses the
    // noise scaled for time-correlated errors.
    const Eigen::VectorXd sigmaRow = R.diagonal().cwiseSqrt();
    {
        const auto inflation = [this](double corrTime) {
            return (corrTime > m_lastDt && m_lastDt > 0.0) ? corrTime / m_lastDt : 1.0;
        };
        const double fc = inflation(m_cfg.codeCorrTimeS);
        const double fp = inflation(m_cfg.phaseCorrTimeS);
        for (int r = 0; r < mSat; ++r)
            R(r, r) *= (withPhase && r % rowsPerSat == 1) ? fp : fc;
    }

    // ---- ZWD soft constraint ----
    if (useZtdConstraint) {
        H(mSat, 4)    = 1.0;
        y(mSat)       = m_ztdPrior - m_x(4);
        R(mSat, mSat) = m_cfg.sigmaZtdConstraint * m_cfg.sigmaZtdConstraint;
    }

    // Outlier screening on post-fit residuals: the receiver clock dominates
    // the innovation covariance, so pre-fit tests cannot see single-row
    // outliers. The worst row whose |v|/sigma exceeds outlierK is given zero
    // weight (H row and y zeroed, unit variance) and the gain is recomputed.
    // Rejected rows are zeroed below; the residual output needs the full rows.
    const Eigen::VectorXd yFull = y;
    const Eigen::MatrixXd hFull = H;
    Eigen::MatrixXd K;
    for (int iter = 0; ; ++iter) {
        const Eigen::MatrixXd PHt = m_P * H.transpose();
        const Eigen::MatrixXd S   = H * PHt + R;
        K = PHt * S.ldlt().solve(Eigen::MatrixXd::Identity(m, m));
        if (m_cfg.outlierK <= 0.0 || iter >= mSat) break;

        const Eigen::VectorXd v = y - H * (K * y);
        int    worst  = -1;
        double worstW = m_cfg.outlierK;
        for (int r = 0; r < mSat; ++r) {
            if (H.row(r).isZero()) continue;
            const double w = std::abs(v(r)) / sigmaRow(r);
            if (w > worstW) { worstW = w; worst = r; }
        }
        if (worst < 0) break;

        const auto* o = valid[static_cast<std::size_t>(worst / rowsPerSat)];
        if (withPhase && worst % rowsPerSat == 1)
            m_pendingReset.insert({o->system, o->prn});
        ++m_rejectedCount;
        H.row(worst).setZero();
        y(worst) = 0.0;
        R.row(worst).setZero();
        R.col(worst).setZero();
        R(worst, worst) = 1.0;
    }

    const Eigen::VectorXd dx = K * y;
    m_x += dx;

    josephUpdate(K, H, R);

    // Post-fit residuals. Pre-fit ones contain the receiver clock change since
    // the last epoch (tens of metres for a free-running clock).
    if (residualsOut) {
        const Eigen::VectorXd post = yFull - hFull * dx;
        residualsOut->clear();
        residualsOut->reserve(valid.size());
        for (int i = 0; i < static_cast<int>(valid.size()); ++i) {
            PppSatResidual sr;
            sr.system    = valid[static_cast<std::size_t>(i)]->system;
            sr.prn       = valid[static_cast<std::size_t>(i)]->prn;
            sr.codeResM  = post(i * rowsPerSat);
            sr.hasPhase  = withPhase;
            if (withPhase)
                sr.phaseResM = post(i * rowsPerSat + 1);
            residualsOut->push_back(sr);
        }
    }

    // Convergence: require convergenceEpochs consecutive epochs with small
    // position shift.  Prevents premature convergence declaration caused by
    // the near-zero shift at the first epoch when ambiguities are bootstrapped
    // exactly to the current modeled range.
    if (m_cfg.kinematic) {
        // The antenna moves, so convergence is judged by the formal sigma.
        // It is not latched: an outage makes the solution unconverged again.
        m_converged = withPhase
            && std::sqrt(m_P.topLeftCorner<3,3>().trace()) < m_cfg.convergedSigmaM;
    } else if (withPhase) {
        const double sx  = m_x(0) - m_prevX;
        const double sy  = m_x(1) - m_prevY;
        const double sz  = m_x(2) - m_prevZ;
        if (std::sqrt(sx*sx + sy*sy + sz*sz) < m_cfg.convergenceM)
            ++m_convergenceStreak;
        else
            m_convergenceStreak = 0;

        if (m_convergenceStreak >= m_cfg.convergenceEpochs)
            m_converged = true;
    }

    m_prevX = m_x(0);
    m_prevY = m_x(1);
    m_prevZ = m_x(2);

    return m_converged;
}

// =============================================================================
//  State accessors
// =============================================================================

void PppFilter::position(double& x, double& y, double& z) const
{
    x = m_x.size() > 0 ? m_x(0) : 0.0;
    y = m_x.size() > 1 ? m_x(1) : 0.0;
    z = m_x.size() > 2 ? m_x(2) : 0.0;
}

Eigen::Vector3d PppFilter::velocity() const
{
    if (!m_cfg.kinematic || m_x.size() < baseDim()) return Eigen::Vector3d::Zero();
    return m_x.segment<3>(VEL_IDX);
}

Eigen::Matrix3d PppFilter::positionCovariance() const
{
    if (m_P.rows() < BASE_DIM) return Eigen::Matrix3d::Zero();
    return m_P.topLeftCorner<3,3>();
}

Eigen::Matrix3d PppFilter::velocityCovariance() const
{
    if (!m_cfg.kinematic || m_P.rows() < baseDim()) return Eigen::Matrix3d::Zero();
    return m_P.block<3,3>(VEL_IDX, VEL_IDX);
}

double PppFilter::clockBiasM() const { return m_x.size() > 3 ? m_x(3) : 0.0; }
double PppFilter::ztdWetM()    const { return m_x.size() > 4 ? m_x(4) : 0.0; }

double PppFilter::slantTropo(const PppObservation& o) const
{
    const double zenith = o.tropoZhdM + m_x(4) * o.mfWet;
    if (!m_cfg.gradients) return zenith;
    return zenith + m_x(gradIdx()) * o.mfNorth + m_x(gradIdx() + 1) * o.mfEast;
}

Eigen::Vector2d PppFilter::gradients() const
{
    if (!m_cfg.gradients || m_x.size() < baseDim()) return Eigen::Vector2d::Zero();
    return m_x.segment<2>(gradIdx());
}

Eigen::Vector2d PppFilter::gradientSigmas() const
{
    if (!m_cfg.gradients || m_P.rows() < baseDim()) return Eigen::Vector2d::Zero();
    return m_P.diagonal().segment<2>(gradIdx()).cwiseMax(0.0).cwiseSqrt();
}

double PppFilter::isbGalM() const
{
    return (m_isbGalIdx >= 0 && m_isbGalIdx < static_cast<int>(m_x.size()))
         ? m_x(m_isbGalIdx) : 0.0;
}

void PppFilter::positionSigma(double& sx, double& sy, double& sz) const
{
    sx = m_P.rows() > 0 ? std::sqrt(std::max(0.0, m_P(0,0))) : 0.0;
    sy = m_P.rows() > 1 ? std::sqrt(std::max(0.0, m_P(1,1))) : 0.0;
    sz = m_P.rows() > 2 ? std::sqrt(std::max(0.0, m_P(2,2))) : 0.0;
}

double PppFilter::ztdSigmaM() const
{
    return m_P.rows() > 4 ? std::sqrt(std::max(0.0, m_P(4,4))) : 0.0;
}

double PppFilter::clkSigmaM() const
{
    return m_P.rows() > 3 ? std::sqrt(std::max(0.0, m_P(3,3))) : 0.0;
}

// =============================================================================
//  ISB management
// =============================================================================

bool PppFilter::needsIsb(GnssSystem system)
{
    return system == GnssSystem::GALILEO;
}

int PppFilter::ensureIsbGal()
{
    if (m_isbGalIdx >= 0) return m_isbGalIdx;

    const int insertAt = baseDim();
    const int oldSize  = static_cast<int>(m_x.size());
    const int newSize  = oldSize + 1;

    Eigen::VectorXd xNew(newSize);
    xNew.head(insertAt)           = m_x.head(insertAt);
    xNew(insertAt)                = 0.0;
    xNew.tail(oldSize - insertAt) = m_x.tail(oldSize - insertAt);
    m_x = std::move(xNew);

    Eigen::MatrixXd pNew = Eigen::MatrixXd::Zero(newSize, newSize);
    pNew.topLeftCorner    (insertAt,           insertAt)           = m_P.topLeftCorner    (insertAt,           insertAt);
    pNew.topRightCorner   (insertAt,           oldSize - insertAt) = m_P.topRightCorner   (insertAt,           oldSize - insertAt);
    pNew.bottomLeftCorner (oldSize - insertAt, insertAt)           = m_P.bottomLeftCorner (oldSize - insertAt, insertAt);
    pNew.bottomRightCorner(oldSize - insertAt, oldSize - insertAt) = m_P.bottomRightCorner(oldSize - insertAt, oldSize - insertAt);
    pNew(insertAt, insertAt) = m_cfg.p0Isb;
    m_P = std::move(pNew);

    for (auto& kv : m_ambIdx)
        if (kv.second >= insertAt) ++kv.second;

    m_isbGalIdx = insertAt;
    return m_isbGalIdx;
}

// =============================================================================
//  Ambiguity management
// =============================================================================

int PppFilter::ensureAmbiguity(GnssSystem system, int prn,
                                double bootstrapValue)
{
    const SatKey key{system, prn};
    const auto it = m_ambIdx.find(key);
    if (it != m_ambIdx.end()) return it->second;

    const int idx = static_cast<int>(m_x.size());

    Eigen::VectorXd xNew(idx + 1);
    xNew.head(idx) = m_x;
    xNew(idx)      = bootstrapValue;
    m_x = std::move(xNew);

    Eigen::MatrixXd pNew = Eigen::MatrixXd::Zero(idx + 1, idx + 1);
    pNew.topLeftCorner(idx, idx) = m_P;
    pNew(idx, idx) = m_cfg.p0Amb;
    m_P = std::move(pNew);

    m_ambIdx[key] = idx;
    return idx;
}

void PppFilter::removeAmbiguity(GnssSystem system, int prn)
{
    const SatKey key{system, prn};
    const auto it = m_ambIdx.find(key);
    if (it == m_ambIdx.end()) return;

    const int rmIdx = it->second;
    const int n     = static_cast<int>(m_x.size());

    Eigen::VectorXd xNew(n - 1);
    xNew.head(rmIdx)     = m_x.head(rmIdx);
    xNew.tail(n-1-rmIdx) = m_x.tail(n-1-rmIdx);
    m_x = std::move(xNew);

    Eigen::MatrixXd pNew(n-1, n-1);
    pNew.topLeftCorner    (rmIdx,     rmIdx)     = m_P.topLeftCorner    (rmIdx,     rmIdx);
    pNew.topRightCorner   (rmIdx,     n-1-rmIdx) = m_P.topRightCorner   (rmIdx,     n-1-rmIdx);
    pNew.bottomLeftCorner (n-1-rmIdx, rmIdx)     = m_P.bottomLeftCorner (n-1-rmIdx, rmIdx);
    pNew.bottomRightCorner(n-1-rmIdx, n-1-rmIdx) = m_P.bottomRightCorner(n-1-rmIdx, n-1-rmIdx);
    m_P = std::move(pNew);

    m_ambIdx.erase(it);
    for (auto& kv : m_ambIdx)
        if (kv.second > rmIdx) --kv.second;

    if (m_isbGalIdx > rmIdx) --m_isbGalIdx;
}

void PppFilter::resetAmbiguity(GnssSystem system, int prn)
{
    removeAmbiguity(system, prn);
    m_prevGf.erase({system, prn});
}

void PppFilter::pruneAbsentSatellites(const std::vector<PppObservation>& obs)
{
    std::set<SatKey> visible;
    for (const auto& o : obs)
        if (o.valid) visible.insert({o.system, o.prn});

    std::vector<SatKey> toRemove;
    for (const auto& kv : m_ambIdx) {
        if (visible.count(kv.first) == 0) {
            m_satAbsentCount[kv.first]++;
            if (m_satAbsentCount[kv.first] >= m_cfg.ambiguityHoldEpochs)
                toRemove.push_back(kv.first);
        } else {
            m_satAbsentCount.erase(kv.first);
        }
    }

    std::sort(toRemove.begin(), toRemove.end(),
        [this](const SatKey& a, const SatKey& b){
            return m_ambIdx.at(a) > m_ambIdx.at(b);
        });
    for (const auto& k : toRemove) {
        m_satAbsentCount.erase(k);
        removeAmbiguity(k.first, k.second);
    }
}

// =============================================================================
//  josephUpdate
// =============================================================================

void PppFilter::josephUpdate(const Eigen::MatrixXd& K,
                              const Eigen::MatrixXd& H,
                              const Eigen::MatrixXd& R)
{
    const int n = static_cast<int>(m_x.size());
    const Eigen::MatrixXd I = Eigen::MatrixXd::Identity(n, n);
    const Eigen::MatrixXd A = I - K * H;
    m_P = A * m_P * A.transpose() + K * R * K.transpose();
    m_P = 0.5 * (m_P + m_P.transpose());
}

// =============================================================================
//  detectCycleSlip
// =============================================================================

bool PppFilter::detectCycleSlip(GnssSystem system, int prn,
                                  double gf_current, double elevRad)
{
    const SatKey key{system, prn};
    const auto it = m_prevGf.find(key);
    if (it == m_prevGf.end()) {
        m_prevGf[key] = gf_current;
        return false;
    }

    const double delta = std::abs(gf_current - it->second);
    it->second = gf_current;

    const double sinEl  = std::sin(std::max(elevRad, 0.1));
    const double base   = m_cfg.gfSlipThreshM + m_cfg.gfSlipRateMs * m_lastDt;
    const double thresh = m_cfg.gfSlipElevScaling ? base / sinEl : base;

    return delta > thresh;
}

// =============================================================================
//  elevSigma
// =============================================================================

double PppFilter::elevSigma(double sigmaBase, double elevRad)
{
    return sigmaBase / std::sin(std::max(elevRad, 0.05));
}
