#include <loki/geodesy/plateMotion.hpp>

#include "networkTests.hpp"

#include <loki/core/exceptions.hpp>
#include <loki/geodesy/coordTransform.hpp>
#include <loki/math/ellipsoid.hpp>
#include <loki/stats/distributions.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>

using namespace loki;

namespace loki::geodesy {

namespace {

constexpr double NOT_A_NUMBER = std::numeric_limits<double>::quiet_NaN();
constexpr double TO_DEG       = 180.0 / std::numbers::pi;
constexpr double MAS          = std::numbers::pi / (180.0 * 3600.0 * 1000.0);
/// Movement [mm/yr] at 1 m from the axis by a rotation of 1 mas/yr.
constexpr double MM_PER_MAS   = 1000.0 * MAS;
/// 1 mas/yr in deg/Myr.
constexpr double DEG_PER_MYR  = 1.0e6 / (3600.0 * 1000.0);
/// Smallest eigenvalue of the normal matrix with a unit diagonal that is not a singularity;
/// two stations 1 km apart still have 1e-8.
constexpr double SINGULAR     = 1.0e-10;
/// A smaller redundancy in some direction means that nothing checks the station.
constexpr double UNCHECKED_REDUNDANCY = 1.0e-6;

Eigen::Index idx(std::size_t i) { return static_cast<Eigen::Index>(i); }

using Design = Eigen::Matrix<double, 2, 6>;

/// Velocity east, north by rotations [mas/yr] and by the origin [mm/yr].
Design design(const PlateStation& s)
{
    static const loki::math::Ellipsoid GRS80 = loki::math::makeEllipsoid(loki::math::EllipsoidModel::GRS80);
    const EcefPoint       p = geod2ecef({s.latDeg, s.lonDeg, 0.0}, GRS80);
    const Eigen::Vector3d x = MM_PER_MAS * Eigen::Vector3d(p.x, p.y, p.z);
    const Eigen::Matrix3d r = ecefEnuRotMat(s.latDeg, s.lonDeg);
    Design                a;
    for (Eigen::Index i = 0; i < 2; ++i) {
        const Eigen::Vector3d axis = r.row(i).transpose();
        a.block<1, 3>(i, 0) = x.cross(axis).transpose();     // e . (w x X) = w . (X x e)
        a.block<1, 3>(i, 3) = axis.transpose();
    }
    return a;
}

/// Smallest eigenvalue after the unknowns are scaled to a unit diagonal, 0 for a zero on it.
double smallestEigenvalue(const Eigen::MatrixXd& n)
{
    if (!(n.diagonal().minCoeff() > 0.0)) return 0.0;
    const Eigen::VectorXd d = n.diagonal().cwiseSqrt().cwiseInverse();
    return Eigen::SelfAdjointEigenSolver<Eigen::MatrixXd>(d.asDiagonal() * n * d.asDiagonal(),
                                                          Eigen::EigenvaluesOnly).eigenvalues()(0);
}

Eigen::MatrixXd inverse(const Eigen::MatrixXd& n)
{
    const Eigen::VectorXd d = n.diagonal().cwiseSqrt().cwiseInverse();
    const Eigen::MatrixXd s = d.asDiagonal() * n * d.asDiagonal();
    const Eigen::MatrixXd q = s.ldlt().solve(Eigen::MatrixXd::Identity(n.rows(), n.cols()));
    return d.asDiagonal() * (0.5 * (q + q.transpose())) * d.asDiagonal();
}

/// Least squares for one choice of stations.
class Adjustment {
public:
    Adjustment(const std::vector<PlateStation>& stations, const std::vector<std::string>& plates,
               const PlateSettings& settings)
        : m_stations(stations), m_plates(plates), m_settings(settings),
          m_size(idx(3 * plates.size() + (settings.originRate ? 3 : 0)))
    {
        m_design.reserve(stations.size());
        m_weights.reserve(stations.size());
        for (const PlateStation& s : stations) {
            m_design.push_back(design(s));
            m_weights.push_back(s.velocity ? Eigen::Matrix2d(s.covariance.inverse())
                                           : Eigen::Matrix2d::Zero());
            m_used.push_back(s.velocity && !s.excluded);
        }
    }

    void solve()
    {
        Eigen::MatrixXd n = Eigen::MatrixXd::Zero(m_size, m_size);
        Eigen::VectorXd b = Eigen::VectorXd::Zero(m_size);
        int             count = 0;
        for (std::size_t i = 0; i < m_stations.size(); ++i) {
            if (!m_used[i]) continue;
            count += 2;
            const Eigen::MatrixXd a = _full(i);
            n += a.transpose() * m_weights[i] * a;
            b += a.transpose() * m_weights[i] * *m_stations[i].velocity;
        }
        for (std::size_t p = 0; p < m_plates.size(); ++p) {
            if (smallestEigenvalue(n.block<3, 3>(idx(3 * p), idx(3 * p))) < SINGULAR) {
                throw DataException("Plate '" + m_plates[p] + "' needs at least two stations with a "
                                    "velocity at different places.");
            }
        }
        if (m_settings.originRate && smallestEigenvalue(n) < SINGULAR) {
            throw DataException("The stations do not separate the velocity of the origin from the "
                                "rotations of the plates: add stations or plates, or set "
                                "estimate_origin_rate to false.");
        }
        cofactor = inverse(n);
        unknowns = cofactor * b;
        dof      = count - static_cast<int>(m_size);
        vTPv     = 0.0;
        for (std::size_t i = 0; i < m_stations.size(); ++i) {
            if (!m_used[i]) continue;
            const Eigen::Vector2d v = residual(i);
            vTPv += v.dot(m_weights[i] * v);
        }
    }

    [[nodiscard]] Eigen::Vector2d model(std::size_t i) const { return _full(i) * unknowns; }
    [[nodiscard]] Eigen::Vector2d residual(std::size_t i) const
    {
        return *m_stations[i].velocity - model(i);
    }
    [[nodiscard]] Eigen::Matrix2d modelCofactor(std::size_t i) const
    {
        const Eigen::MatrixXd a = _full(i);
        return a * cofactor * a.transpose();
    }

    /// Of the residual: the station is a part of the solution, or it is only compared with it.
    [[nodiscard]] Eigen::Matrix2d residualCofactor(std::size_t i) const
    {
        const Eigen::Matrix2d q = m_used[i] ? Eigen::Matrix2d(m_stations[i].covariance - modelCofactor(i))
                                            : Eigen::Matrix2d(m_stations[i].covariance + modelCofactor(i));
        return 0.5 * (q + q.transpose());
    }

    /// Chance of the residual, NaN when nothing checks the station.
    [[nodiscard]] double pValue(std::size_t i, double* statistic = nullptr) const
    {
        const Eigen::Matrix2d q = residualCofactor(i);
        const Eigen::Matrix2d l = m_stations[i].covariance.llt().matrixL();
        const Eigen::Matrix2d w = l.inverse() * q * l.inverse().transpose();    // redundancy
        const double lowest = Eigen::SelfAdjointEigenSolver<Eigen::Matrix2d>(w, Eigen::EigenvaluesOnly)
                                  .eigenvalues()(0);
        if (lowest < UNCHECKED_REDUNDANCY) return NOT_A_NUMBER;
        const Eigen::Vector2d v = residual(i);
        const double          t = v.dot(q.inverse() * v);
        if (statistic != nullptr) *statistic = t;
        // A station outside the solution is added to it for the test.
        return m_used[i] ? correctionPValue(t, 2, vTPv, dof, m_settings.scaleBySigma0)
                         : correctionPValue(t, 2, vTPv + t, dof + 2, m_settings.scaleBySigma0);
    }

    [[nodiscard]] bool used(std::size_t i) const { return m_used[i]; }
    void remove(std::size_t i) { m_used[i] = false; }

    Eigen::MatrixXd cofactor;
    Eigen::VectorXd unknowns;
    double          vTPv{0.0};
    int             dof{0};

private:
    const std::vector<PlateStation>& m_stations;
    const std::vector<std::string>&  m_plates;
    const PlateSettings&             m_settings;
    Eigen::Index                     m_size;
    std::vector<Design>              m_design;
    std::vector<Eigen::Matrix2d>     m_weights;
    std::vector<bool>                m_used;

    [[nodiscard]] Eigen::MatrixXd _full(std::size_t i) const
    {
        Eigen::MatrixXd a = Eigen::MatrixXd::Zero(2, m_size);
        a.middleCols<3>(idx(3 * m_stations[i].plate)) = m_design[i].leftCols<3>();
        if (m_settings.originRate) a.rightCols<3>() = m_design[i].rightCols<3>();
        return a;
    }
};

/// Index of the worst station below the significance, or the count of all.
std::size_t worst(const Adjustment& a, std::size_t count, double significance)
{
    std::size_t found   = count;
    double      largest = 0.0;
    for (std::size_t i = 0; i < count; ++i) {
        double t = 0.0;
        // The statistic orders the stations also where the p-values are all zero.
        if (a.used(i) && a.pValue(i, &t) < significance && t > largest) {
            found   = i;
            largest = t;
        }
    }
    return found;
}

PlateRotation rotation(const Eigen::Vector3d& omega, const Eigen::Matrix3d& covariance,
                       const PlateMotion& m)
{
    PlateRotation r;
    r.omega      = omega;
    r.covariance = covariance;
    r.pole       = eulerPole(omega, covariance);
    const double t = m.varianceFactor * omega.dot(covariance.ldlt().solve(omega));
    r.pValue       = correctionPValue(t, 3, m.vTPv + t, m.dof + 3, m.scaled);
    return r;
}

} // namespace

EulerPole eulerPole(const Eigen::Vector3d& omega, const Eigen::Matrix3d& covariance)
{
    EulerPole    p;
    const double size = omega.norm();
    if (!(size > 0.0)) {
        p.latDeg = p.lonDeg = p.sigmaRate = NOT_A_NUMBER;
        p.covariance.setConstant(NOT_A_NUMBER);
        return p;
    }
    const Eigen::Vector3d up  = omega / size;
    const double          lat = std::atan2(omega.z(), std::hypot(omega.x(), omega.y()));
    const double          lon = std::atan2(omega.y(), omega.x());
    p.latDeg    = lat * TO_DEG;
    p.lonDeg    = lon * TO_DEG;
    p.rate      = size * DEG_PER_MYR;
    p.sigmaRate = std::sqrt(std::max(0.0, up.dot(covariance * up))) * DEG_PER_MYR;
    Eigen::Matrix<double, 2, 3> axes;
    axes << -std::sin(lon), std::cos(lon), 0.0,
            -std::sin(lat) * std::cos(lon), -std::sin(lat) * std::sin(lon), std::cos(lat);
    axes *= TO_DEG / size;
    p.covariance = axes * covariance * axes.transpose();
    return p;
}

PlateMotion estimatePlateMotion(const std::vector<PlateStation>& stations,
                                const std::vector<std::string>& plates, const PlateSettings& settings)
{
    if (plates.empty() || stations.empty()) throw DataException("No plate with stations was given.");
    for (const PlateStation& s : stations) {
        if (s.plate >= plates.size()) throw DataException("Station '" + s.name + "' has no plate.");
        if (s.velocity && !(s.covariance.determinant() > 0.0 && s.covariance(0, 0) > 0.0)) {
            throw DataException("The accuracy of station '" + s.name + "' must be positive.");
        }
    }
    const std::size_t n = stations.size();
    Adjustment        a(stations, plates, settings);
    PlateMotion       m;
    a.solve();
    while (settings.removeOutliers) {
        const std::size_t i = worst(a, n, settings.significance);
        if (i == n) break;
        a.remove(i);
        m.removed.push_back(i);
        a.solve();
    }

    m.vTPv   = a.vTPv;
    m.dof    = a.dof;
    m.sigma0 = m.dof > 0 ? std::sqrt(m.vTPv / m.dof) : NOT_A_NUMBER;
    m.pValue = NOT_A_NUMBER;
    if (m.dof > 0) {
        const double lower = stats::chi2Cdf(m.vTPv, m.dof);
        m.pValue           = 2.0 * std::min(lower, 1.0 - lower);
        m.scaled           = settings.scaleBySigma0;
        if (m.scaled) m.varianceFactor = m.sigma0 * m.sigma0;
    }
    m.covariance = m.varianceFactor * a.cofactor;
    m.used.assign(plates.size(), 0);
    for (std::size_t i = 0; i < n; ++i) {
        PlateVelocity v;
        v.model           = a.model(i);
        v.modelCovariance = m.varianceFactor * a.modelCofactor(i);
        v.residual.setConstant(NOT_A_NUMBER);
        v.residualCovariance.setConstant(NOT_A_NUMBER);
        v.pValue = NOT_A_NUMBER;
        if (stations[i].velocity) {
            v.residual           = a.residual(i);
            v.residualCovariance = m.varianceFactor * a.residualCofactor(i);
            v.pValue             = a.pValue(i);
            if (stations[i].excluded) v.fit = PlateFit::EXCLUDED;
            else if (!a.used(i)) v.fit = PlateFit::REMOVED;
            else if (std::isnan(v.pValue)) v.fit = PlateFit::UNCHECKED;
            else v.fit = v.pValue < settings.significance ? PlateFit::DIFFERENT : PlateFit::GOOD;
            if (a.used(i)) ++m.used[stations[i].plate];
        }
        m.stations.push_back(v);
    }
    for (std::size_t p = 0; p < plates.size(); ++p) {
        m.plates.push_back(rotation(a.unknowns.segment<3>(idx(3 * p)),
                                    m.covariance.block<3, 3>(idx(3 * p), idx(3 * p)), m));
    }
    if (settings.originRate) {
        m.originRate       = a.unknowns.tail<3>();
        m.originCovariance = m.covariance.bottomRightCorner<3, 3>();
    }
    return m;
}

PlateRotation relativeRotation(const PlateMotion& motion, std::size_t moving, std::size_t fixed)
{
    if (moving >= motion.plates.size() || fixed >= motion.plates.size() || moving == fixed) {
        throw DataException("relativeRotation needs two different plates.");
    }
    const auto block = [&](std::size_t i, std::size_t k) -> Eigen::Matrix3d {
        return motion.covariance.block<3, 3>(idx(3 * i), idx(3 * k));
    };
    const Eigen::Matrix3d c = block(moving, moving) + block(fixed, fixed) - block(moving, fixed)
                              - block(fixed, moving);
    return rotation(motion.plates[moving].omega - motion.plates[fixed].omega, c, motion);
}

} // namespace loki::geodesy
