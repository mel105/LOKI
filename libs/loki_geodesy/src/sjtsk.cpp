#include <loki/geodesy/sjtsk.hpp>

#include <loki/core/exceptions.hpp>

#include <cmath>
#include <numbers>

using namespace loki;
using namespace loki::math;

namespace loki::geodesy {

namespace {

constexpr double DEG2RAD        = std::numbers::pi / 180.0;
constexpr double ARCSEC2DEG     = 1.0 / 3600.0;
constexpr double PPM            = 1.0e-6;
constexpr double TOLERANCE_M    = 1.0e-7;
constexpr int    MAX_ITERATIONS = 20;

/// Official key ETRS89 (ETRF2000) to S-JTSK on the Bessel ellipsoid, coordinate frame rotation.
struct Key {
    Eigen::Vector3d translation;   // [m]
    Eigen::Vector3d rotation;      // [arcsec]
    double          scalePpm;
};

// GKU Bratislava, technical report 2014, EPSG:8365.
const Key KEY_SK{{-485.014055, -169.473618, -483.842943}, {7.78625453, 4.39770887, 4.10248899}, 0.0};

// VUGTK, method ETRF2000 to S-JTSK, variant 2 (2010).
const Key KEY_CZ{{-572.203, -85.328, -461.934}, {4.97311727, 1.52900087, 5.24832714}, -3.5393};

/// The two official keys of each country are the inverse of each other only with
/// the matrix used here: the full one for Slovakia, the linearised one for Czechia.
/// The other one is wrong by about 5 mm.
Eigen::Matrix3d keyMatrix(const Key& key, bool full)
{
    const Eigen::Vector3d r = key.rotation * ARCSEC2DEG * DEG2RAD;
    Eigen::Matrix3d       m;
    if (full) {
        m = (Eigen::AngleAxisd(-r.z(), Eigen::Vector3d::UnitZ())
             * Eigen::AngleAxisd(-r.y(), Eigen::Vector3d::UnitY())
             * Eigen::AngleAxisd(-r.x(), Eigen::Vector3d::UnitX()))
                .toRotationMatrix();
    } else {
        m <<    1.0,  r.z(), -r.y(),
             -r.z(),    1.0,  r.x(),
              r.y(), -r.x(),    1.0;
    }
    return (1.0 + key.scalePpm * PPM) * m;
}

/// Correction of the modified Krovak projection (VUGTK 2010), (dY, dX) [m].
Eigen::Vector2d modifiedKrovak(double y, double x)
{
    constexpr double A1 = 0.2946529277e-01,  A2 = 0.2515965696e-01;
    constexpr double A3 = 0.1193845912e-06,  A4 = -0.4668270147e-06;
    constexpr double A5 = 0.9233980362e-11,  A6 = 0.1523735715e-11;
    constexpr double A7 = 0.1696780024e-17,  A8 = 0.4408314235e-17;
    constexpr double A9 = -0.8331083518e-23, A10 = -0.3689471323e-23;
    constexpr double Y0 = 654000.0, X0 = 1089000.0;

    const double yr = y - Y0, xr = x - X0;
    const double y2 = yr * yr, x2 = xr * xr;
    const double y4 = y2 * y2, x4 = x2 * x2;
    const double dY = A2 + A3 * yr + A4 * xr + 2.0 * A5 * yr * xr + A6 * (x2 - y2)
                      + A8 * xr * (x2 - 3.0 * y2) + A7 * yr * (3.0 * x2 - y2)
                      - 4.0 * A10 * yr * xr * (x2 - y2) + A9 * (x4 + y4 - 6.0 * x2 * y2);
    const double dX = A1 + A3 * xr - A4 * yr - 2.0 * A6 * yr * xr + A5 * (x2 - y2)
                      + A7 * xr * (x2 - 3.0 * y2) - A8 * yr * (3.0 * x2 - y2)
                      + 4.0 * A9 * yr * xr * (x2 - y2) + A10 * (x4 + y4 - 6.0 * x2 * y2);
    return {dY, dX};
}

const Ellipsoid& grs80()
{
    static const Ellipsoid ell = makeEllipsoid(EllipsoidModel::GRS80);
    return ell;
}

const Ellipsoid& bessel()
{
    static const Ellipsoid ell = makeEllipsoid(EllipsoidModel::BESSEL);
    return ell;
}

std::string gridOf(JtskRealisation realisation)
{
    return realisation == JtskRealisation::SK ? "sk_gku_JTSK03_to_JTSK.tif"
                                              : "cz_cuzk_table_-y-x_3_v1710.tif";
}

std::string gridOf(HeightReference reference)
{
    switch (reference) {
        case HeightReference::BPV_SK:      return "sk_gku_Slovakia_ETRS89h_to_Baltic1957.tif";
        case HeightReference::EVRF2007_SK: return "sk_gku_Slovakia_ETRS89h_to_EVRF2007.tif";
        case HeightReference::BPV_CZ:      break;
    }
    return "cz_cuzk_CR-2005.tif";
}

} // namespace

JtskRealisation jtskRealisationFromString(const std::string& name)
{
    if (name == "sk")        return JtskRealisation::SK;
    if (name == "sk_jtsk03") return JtskRealisation::SK_JTSK03;
    if (name == "cz")        return JtskRealisation::CZ;
    throw ConfigException("Unknown realisation of S-JTSK '" + name + "'.");
}

HeightReference heightReferenceFromString(const std::string& name)
{
    if (name == "bpv_sk")      return HeightReference::BPV_SK;
    if (name == "bpv_cz")      return HeightReference::BPV_CZ;
    if (name == "evrf2007_sk") return HeightReference::EVRF2007_SK;
    throw ConfigException("Unknown height system '" + name + "'.");
}

// -----------------------------------------------------------------------------
//  S-JTSK
// -----------------------------------------------------------------------------

SjtskSystem::SjtskSystem(JtskRealisation realisation, bool eastNorth)
    : m_realisation(realisation)
    , m_eastNorth(eastNorth)
    , m_krovak(krovakParameters(), bessel())
    , m_rotation(realisation == JtskRealisation::CZ ? keyMatrix(KEY_CZ, false)
                                                    : keyMatrix(KEY_SK, true))
    , m_translation(realisation == JtskRealisation::CZ ? KEY_CZ.translation : KEY_SK.translation)
{
    if (realisation != JtskRealisation::SK_JTSK03) {
        m_grid = std::make_shared<const GeodeticGrid>(findGrid(gridOf(realisation)));
    }
}

double SjtskSystem::_heightOfKey(double h) const noexcept
{
    // The Slovak key is defined for the height zero, S-JTSK does not depend on it.
    return m_realisation == JtskRealisation::CZ ? h : 0.0;
}

GeodPoint SjtskSystem::_besselOfKey(const GeodPoint& etrs89) const
{
    const EcefPoint       p = geod2ecef({etrs89.lat, etrs89.lon, _heightOfKey(etrs89.h)}, grs80());
    const Eigen::Vector3d q = m_rotation * Eigen::Vector3d(p.x, p.y, p.z) + m_translation;
    return ecef2geod({q.x(), q.y(), q.z()}, bessel());
}

Eigen::Vector2d SjtskSystem::forward(const GeodPoint& etrs89) const
{
    GeodPoint b = _besselOfKey(etrs89);
    if (m_realisation == JtskRealisation::SK) {
        const double dLat = m_grid->bilinear(b.lon, b.lat, 0) * ARCSEC2DEG;
        const double dLon = m_grid->bilinear(b.lon, b.lat, 1) * ARCSEC2DEG;
        b.lat += dLat;
        b.lon += dLon;
    }
    const MapPoint  m = m_krovak.forward(b.lat, b.lon);
    Eigen::Vector2d en(m.easting, m.northing);
    if (m_realisation == JtskRealisation::CZ) {
        en += modifiedKrovak(-m.easting, -m.northing);
        // The table belongs to S-JTSK and leads to S-JTSK/05: the opposite direction.
        const Eigen::Vector2d jtsk05 = en;
        for (int i = 0; i < MAX_ITERATIONS; ++i) {
            const Eigen::Vector2d next =
                jtsk05 - Eigen::Vector2d(m_grid->biquadratic(en(0), en(1), 0),
                                         m_grid->biquadratic(en(0), en(1), 1));
            const double change = (next - en).norm();
            en = next;
            if (change < TOLERANCE_M) break;
        }
    }
    return _sign() * en;
}

Eigen::Matrix3d SjtskSystem::jacobian(const GeodPoint& etrs89) const
{
    const double          h = _heightOfKey(etrs89.h);
    const GeodPoint       b = _besselOfKey(etrs89);
    const Eigen::Matrix3d toBesselRad =
        jacobianEcefGeod(b.lat, b.lon, b.h, bessel()).inverse() * m_rotation
        * jacobianEcefGeod(etrs89.lat, etrs89.lon, h, grs80());

    Eigen::Matrix3d j = Eigen::Matrix3d::Identity();
    j.topRows<2>()    = _sign() * m_krovak.jacobian(b.lat, b.lon) * toBesselRad.topRows<2>();
    j.topLeftCorner<2, 2>() *= DEG2RAD;
    if (m_realisation != JtskRealisation::CZ) j.topRightCorner<2, 1>().setZero();
    return j;
}

GeodPoint SjtskSystem::inverse(const Eigen::Vector2d& plane, double h) const
{
    // Start without the corrections, about 1 m from the result.
    const Eigen::Vector2d en = _sign() * plane;
    const GeodPoint       b  = m_krovak.inverse(en(0), en(1));
    const EcefPoint       p  = geod2ecef(b, bessel());
    const Eigen::Vector3d q  =
        m_rotation.inverse() * (Eigen::Vector3d(p.x, p.y, p.z) - m_translation);
    GeodPoint g = ecef2geod({q.x(), q.y(), q.z()}, grs80());
    g.h         = h;

    for (int i = 0; i < MAX_ITERATIONS; ++i) {
        const Eigen::Vector2d misclosure = plane - forward(g);
        if (misclosure.norm() < TOLERANCE_M) return g;
        const Eigen::Matrix2d j    = jacobian(g).topLeftCorner<2, 2>();
        const Eigen::Vector2d step = j.inverse() * misclosure;
        g.lat += step(0);
        g.lon += step(1);
    }
    throw ConvergenceException("The inverse transformation of " + name() + " did not converge.");
}

double SjtskSystem::heightFactor(const GeodPoint& etrs89) const
{
    const GeodPoint b       = _besselOfKey(etrs89);
    const double    lat     = etrs89.lat * DEG2RAD;
    const double    rGrs    = grs80().R(lat);
    const double    rBessel = bessel().R(lat);
    const double    scale   = std::cbrt(m_rotation.determinant());
    // Ground to the height used by the key, the key, Bessel height to the ellipsoid.
    return (rGrs + _heightOfKey(etrs89.h)) / (rGrs + etrs89.h) * scale * rBessel / (rBessel + b.h);
}

ProjectionDistortion SjtskSystem::distortion(const GeodPoint& etrs89) const
{
    const GeodPoint b = _besselOfKey(etrs89);
    return m_krovak.distortion(b.lat, b.lon);
}

std::string SjtskSystem::name() const
{
    switch (m_realisation) {
        case JtskRealisation::SK:        return "S-JTSK (SK)";
        case JtskRealisation::SK_JTSK03: return "S-JTSK JTSK03 (SK)";
        case JtskRealisation::CZ:        break;
    }
    return "S-JTSK (CZ)";
}

std::string SjtskSystem::description() const
{
    switch (m_realisation) {
        case JtskRealisation::SK:
            return "Krovak, key of GKU 2014 and grid JTSK03 to JTSK (c) GKU, accuracy about 5 cm";
        case JtskRealisation::SK_JTSK03:
            return "Krovak, key of GKU 2014";
        case JtskRealisation::CZ:
            break;
    }
    return "modified Krovak, key of VUGTK 2010 and table v1710 (c) CUZK, accuracy about 4 cm";
}

// -----------------------------------------------------------------------------
//  Heights
// -----------------------------------------------------------------------------

HeightSystem::HeightSystem(HeightReference reference)
    : m_reference(reference)
    , m_grid(std::make_shared<const GeodeticGrid>(findGrid(gridOf(reference))))
{}

double HeightSystem::anomaly(double latDeg, double lonDeg) const
{
    return m_grid->bilinear(lonDeg, latDeg);
}

std::string HeightSystem::name() const
{
    return m_reference == HeightReference::EVRF2007_SK ? "EVRF2007" : "Bpv";
}

std::string HeightSystem::description() const
{
    switch (m_reference) {
        case HeightReference::BPV_SK:
            return "Bpv, quasigeoid DVRM05 (c) GKU, accuracy about 3 cm";
        case HeightReference::EVRF2007_SK:
            return "EVRF2007, quasigeoid DMQSK2014-E (c) GKU, accuracy about 3 cm";
        case HeightReference::BPV_CZ:
            break;
    }
    return "Bpv, quasigeoid CR-2005 (c) CUZK, accuracy about 3 cm";
}

} // namespace loki::geodesy
