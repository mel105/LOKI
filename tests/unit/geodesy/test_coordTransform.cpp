#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <loki/geodesy/coordTransform.hpp>
#include <loki/math/ellipsoid.hpp>

#include <cmath>
#include <utility>
#include <vector>

using namespace loki::geodesy;
using loki::math::EllipsoidModel;
using loki::math::makeEllipsoid;
using Catch::Matchers::WithinAbs;

namespace {

// GOPE00CZE reference position, ITRF2020 [m].
constexpr double GOPE_X = 3979316.439;
constexpr double GOPE_Y = 1050312.253;
constexpr double GOPE_Z = 4857066.904;

constexpr double TOL_M   = 1.0e-4;   // 0.1 mm
constexpr double TOL_DEG = 1.0e-9;   // ~0.1 mm on the Earth surface

} // namespace

TEST_CASE("geod2ecef: equator / Greenwich gives (a, 0, 0)", "[geodesy][coord]")
{
    const auto ell = makeEllipsoid(EllipsoidModel::WGS84);
    const auto p   = geod2ecef({0.0, 0.0, 0.0}, ell);
    REQUIRE_THAT(p.x, WithinAbs(ell.a, TOL_M));
    REQUIRE_THAT(p.y, WithinAbs(0.0, TOL_M));
    REQUIRE_THAT(p.z, WithinAbs(0.0, TOL_M));
}

TEST_CASE("geod2ecef: north pole gives (0, 0, b)", "[geodesy][coord]")
{
    const auto ell = makeEllipsoid(EllipsoidModel::GRS80);
    const auto p   = geod2ecef({90.0, 0.0, 0.0}, ell);
    // geod2ecef clamps latitude 1e-10 rad below the pole (~0.6 mm in x).
    REQUIRE_THAT(p.x, WithinAbs(0.0, 1.0e-3));
    REQUIRE_THAT(p.y, WithinAbs(0.0, TOL_M));
    REQUIRE_THAT(p.z, WithinAbs(ell.b, TOL_M));
}

TEST_CASE("geod2ecef: height adds along the ellipsoid normal", "[geodesy][coord]")
{
    const auto ell = makeEllipsoid(EllipsoidModel::WGS84);
    const auto p   = geod2ecef({0.0, 90.0, 1000.0}, ell);
    REQUIRE_THAT(p.x, WithinAbs(0.0, TOL_M));
    REQUIRE_THAT(p.y, WithinAbs(ell.a + 1000.0, TOL_M));
    REQUIRE_THAT(p.z, WithinAbs(0.0, TOL_M));
}

TEST_CASE("ecef2geod -> geod2ecef round trip reproduces GOPE", "[geodesy][coord]")
{
    const auto ell = makeEllipsoid(EllipsoidModel::GRS80);
    const EcefPoint in{GOPE_X, GOPE_Y, GOPE_Z};
    const auto g   = ecef2geod(in, ell);
    const auto out = geod2ecef(g, ell);

    // GOPE (Ondrejov) lies near 49.9 N, 14.8 E, a few hundred metres high.
    REQUIRE(g.lat > 49.0);
    REQUIRE(g.lat < 51.0);
    REQUIRE(g.lon > 14.0);
    REQUIRE(g.lon < 15.5);
    REQUIRE(g.h   > 0.0);
    REQUIRE(g.h   < 1000.0);

    REQUIRE_THAT(out.x, WithinAbs(in.x, TOL_M));
    REQUIRE_THAT(out.y, WithinAbs(in.y, TOL_M));
    REQUIRE_THAT(out.z, WithinAbs(in.z, TOL_M));
}

TEST_CASE("geod2ecef -> ecef2geod round trip over a global grid", "[geodesy][coord]")
{
    const auto ell = makeEllipsoid(EllipsoidModel::WGS84);
    const std::vector<double> lats{-89.0, -60.0, -12.5, 0.0, 33.3, 49.9, 75.0, 89.0};
    const std::vector<double> lons{-179.0, -90.0, -1.0, 0.0, 14.8, 120.0, 179.0};
    const std::vector<double> hs  {-100.0, 0.0, 500.0, 20200000.0};

    for (double lat : lats) {
        for (double lon : lons) {
            for (double h : hs) {
                const auto e = geod2ecef({lat, lon, h}, ell);
                const auto g = ecef2geod(e, ell);
                INFO("lat=" << lat << " lon=" << lon << " h=" << h);
                REQUIRE_THAT(g.lat, WithinAbs(lat, TOL_DEG));
                REQUIRE_THAT(g.lon, WithinAbs(lon, TOL_DEG));
                REQUIRE_THAT(g.h,   WithinAbs(h,   1.0e-3));
            }
        }
    }
}

TEST_CASE("sphere2ecef -> ecef2sphere round trip", "[geodesy][coord]")
{
    const SpherePoint in{49.9, 14.8, 6371000.0};
    const auto e   = sphere2ecef(in);
    const auto out = ecef2sphere(e);
    REQUIRE_THAT(std::sqrt(e.x * e.x + e.y * e.y + e.z * e.z), WithinAbs(in.radius, TOL_M));
    REQUIRE_THAT(out.lat,    WithinAbs(in.lat, TOL_DEG));
    REQUIRE_THAT(out.lon,    WithinAbs(in.lon, TOL_DEG));
    REQUIRE_THAT(out.radius, WithinAbs(in.radius, TOL_M));
}

TEST_CASE("ecef2enu: point straight above origin is pure Up", "[geodesy][coord]")
{
    const auto ell = makeEllipsoid(EllipsoidModel::WGS84);
    const GeodPoint origin{49.9, 14.8, 500.0};
    const auto above = geod2ecef({origin.lat, origin.lon, origin.h + 100.0}, ell);
    const auto enu   = ecef2enu(above, origin, RefBody::ELLIPSOID, ell);
    REQUIRE_THAT(enu.e, WithinAbs(0.0,   TOL_M));
    REQUIRE_THAT(enu.n, WithinAbs(0.0,   TOL_M));
    REQUIRE_THAT(enu.u, WithinAbs(100.0, TOL_M));
}

TEST_CASE("ecef2enu -> enu2ecef round trip", "[geodesy][coord]")
{
    const auto ell = makeEllipsoid(EllipsoidModel::WGS84);
    const GeodPoint origin{49.9, 14.8, 500.0};
    const EcefPoint p{GOPE_X + 1234.5, GOPE_Y - 678.9, GOPE_Z + 42.0};
    const auto enu = ecef2enu(p, origin, RefBody::ELLIPSOID, ell);
    const auto out = enu2ecef(enu, origin, RefBody::ELLIPSOID, ell);
    REQUIRE_THAT(out.x, WithinAbs(p.x, TOL_M));
    REQUIRE_THAT(out.y, WithinAbs(p.y, TOL_M));
    REQUIRE_THAT(out.z, WithinAbs(p.z, TOL_M));
}

TEST_CASE("ecefEnuRotMat is orthonormal", "[geodesy][coord]")
{
    const Eigen::Matrix3d r = ecefEnuRotMat(49.9, 14.8);
    const Eigen::Matrix3d i = r * r.transpose();
    REQUIRE((i - Eigen::Matrix3d::Identity()).cwiseAbs().maxCoeff() < 1.0e-12);
    REQUIRE_THAT(r.determinant(), WithinAbs(1.0, 1.0e-12));
}

TEST_CASE("enu2aes: azimuth, elevation and slant of simple vectors", "[geodesy][coord]")
{
    const auto north = enu2aes({0.0, 100.0, 0.0});
    REQUIRE_THAT(north.az,    WithinAbs(0.0,   1.0e-9));
    REQUIRE_THAT(north.el,    WithinAbs(0.0,   1.0e-9));
    REQUIRE_THAT(north.slant, WithinAbs(100.0, 1.0e-9));

    const auto east45 = enu2aes({100.0, 0.0, 100.0});
    REQUIRE_THAT(east45.az,    WithinAbs(90.0, 1.0e-9));
    REQUIRE_THAT(east45.el,    WithinAbs(45.0, 1.0e-9));
    REQUIRE_THAT(east45.slant, WithinAbs(100.0 * std::sqrt(2.0), 1.0e-9));

    const auto back = aes2enu(east45);
    REQUIRE_THAT(back.e, WithinAbs(100.0, 1.0e-9));
    REQUIRE_THAT(back.n, WithinAbs(0.0,   1.0e-9));
    REQUIRE_THAT(back.u, WithinAbs(100.0, 1.0e-9));
}

TEST_CASE("trGeod2Ecef -> trEcef2Geod preserves position and covariance", "[geodesy][coord]")
{
    const auto ell = makeEllipsoid(EllipsoidModel::GRS80);
    Eigen::VectorXd geod(3);
    geod << 49.9, 14.8, 500.0;
    Eigen::MatrixXd cov = Eigen::MatrixXd::Zero(3, 3);
    cov(0, 0) = 1.0e-14;   // [deg^2]
    cov(1, 1) = 2.0e-14;   // [deg^2]
    cov(2, 2) = 4.0e-4;    // [m^2]

    Eigen::VectorXd ecef;
    Eigen::MatrixXd ecefCov;
    trGeod2Ecef(geod, cov, ell, ecef, ecefCov);

    Eigen::VectorXd geodBack;
    Eigen::MatrixXd covBack;
    trEcef2Geod(ecef, ecefCov, ell, geodBack, covBack);

    REQUIRE((geodBack - geod).cwiseAbs().maxCoeff() < 1.0e-8);
    REQUIRE((covBack - cov).cwiseAbs().maxCoeff() < 1.0e-9 * cov.maxCoeff() + 1.0e-20);
}

TEST_CASE("SPHERE <-> ENU uses the same origin as ECEF <-> ENU", "[geodesy][coord]")
{
    const auto ell = makeEllipsoid(EllipsoidModel::WGS84);
    const EcefPoint   p{GOPE_X, GOPE_Y, GOPE_Z};
    const SpherePoint s = ecef2sphere(p);
    const Eigen::MatrixXd cov = Eigen::MatrixXd::Zero(3, 3);
    Eigen::VectorXd ecef(3), sph(3);
    ecef << p.x, p.y, p.z;
    sph << s.lat, s.lon, s.radius;

    // The height of the origin is a radius when the reference body is a sphere.
    const std::vector<std::pair<RefBody, GeodPoint>> cases{
        {RefBody::ELLIPSOID, {49.9, 14.8, 500.0}},
        {RefBody::SPHERE,    {49.7, 14.8, 6365000.0}}};
    for (const auto& [ref, origin] : cases) {
        const EnuPoint expected = ecef2enu(p, origin, ref, ell);
        Eigen::VectorXd enu, enuFromEcef, back;
        Eigen::MatrixXd covOut;
        trSphere2Enu(sph, cov, origin, ref, ell, enu, covOut);
        trEcef2Enu(ecef, cov, origin, ref, ell, enuFromEcef, covOut);
        REQUIRE_THAT(enu(0), WithinAbs(expected.e, TOL_M));
        REQUIRE_THAT(enu(1), WithinAbs(expected.n, TOL_M));
        REQUIRE_THAT(enu(2), WithinAbs(expected.u, TOL_M));
        REQUIRE((enu - enuFromEcef).cwiseAbs().maxCoeff() < TOL_M);

        trEnu2Sphere(enu, cov, origin, ref, ell, back, covOut);
        REQUIRE_THAT(back(0), WithinAbs(s.lat, TOL_DEG));
        REQUIRE_THAT(back(1), WithinAbs(s.lon, TOL_DEG));
        REQUIRE_THAT(back(2), WithinAbs(s.radius, TOL_M));

        const SpherePoint pt = enu2sphere(sphere2enu(s, origin, ref, ell), origin, ref, ell);
        REQUIRE_THAT(pt.lat,    WithinAbs(s.lat, TOL_DEG));
        REQUIRE_THAT(pt.radius, WithinAbs(s.radius, TOL_M));
    }
}
