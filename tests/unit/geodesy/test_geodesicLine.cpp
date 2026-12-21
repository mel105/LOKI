#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <loki/geodesy/geodesicLine.hpp>
#include <loki/math/ellipsoid.hpp>

#include <cmath>
#include <numbers>

using namespace loki::geodesy;
using loki::math::EllipsoidModel;
using loki::math::makeEllipsoid;
using Catch::Matchers::WithinAbs;

namespace {

double dms(double d, double m, double s)
{
    const double sign = (d < 0.0) ? -1.0 : 1.0;
    return sign * (std::abs(d) + m / 60.0 + s / 3600.0);
}

// Geoscience Australia worked example (Flinders Peak -> Buninyong, GRS80):
// distance 54972.271 m, forward azimuth 306 52 05.37, reverse 127 10 25.07.
const double FLINDERS_LAT  = dms(-37.0, 57.0,  3.72030);
const double FLINDERS_LON  = dms(144.0, 25.0, 29.52440);
const double BUNINYONG_LAT = dms(-37.0, 39.0, 10.15610);
const double BUNINYONG_LON = dms(143.0, 55.0, 35.38390);
constexpr double FB_DISTANCE = 54972.271;
const double FB_AZ_FWD = dms(306.0, 52.0,  5.37);
const double FB_AZ_REV = dms(127.0, 10.0, 25.07);

constexpr double ARCSEC = 1.0 / 3600.0;

// Mean Earth radius used by haversine() [m].
constexpr double EARTH_RADIUS = 6371008.8;

} // namespace

TEST_CASE("vincentyInverse: Flinders Peak -> Buninyong reference", "[geodesy][geodesic]")
{
    const auto ell = makeEllipsoid(EllipsoidModel::GRS80);
    const auto r = vincentyInverse(FLINDERS_LAT, FLINDERS_LON,
                                   BUNINYONG_LAT, BUNINYONG_LON, ell);
    REQUIRE_THAT(r.distance,   WithinAbs(FB_DISTANCE, 1.0e-3));
    REQUIRE_THAT(r.azimuthFwd, WithinAbs(FB_AZ_FWD, 0.01 * ARCSEC));
    REQUIRE_THAT(r.azimuthRev, WithinAbs(FB_AZ_REV, 0.01 * ARCSEC));
}

TEST_CASE("vincentyDirect: Flinders Peak -> Buninyong reference", "[geodesy][geodesic]")
{
    const auto ell = makeEllipsoid(EllipsoidModel::GRS80);
    const auto r = vincentyDirect(FLINDERS_LAT, FLINDERS_LON, FB_AZ_FWD, FB_DISTANCE, ell);
    REQUIRE_THAT(r.lat2,       WithinAbs(BUNINYONG_LAT, 1.0e-4 * ARCSEC));
    REQUIRE_THAT(r.lon2,       WithinAbs(BUNINYONG_LON, 1.0e-4 * ARCSEC));
    REQUIRE_THAT(r.azimuthRev, WithinAbs(FB_AZ_REV, 0.01 * ARCSEC));
}

TEST_CASE("vincentyDirect inverts vincentyInverse", "[geodesy][geodesic]")
{
    const auto ell = makeEllipsoid(EllipsoidModel::WGS84);
    const double lat1 = 49.9, lon1 = 14.8, lat2 = 48.15, lon2 = 17.1;
    const auto inv = vincentyInverse(lat1, lon1, lat2, lon2, ell);
    const auto dir = vincentyDirect(lat1, lon1, inv.azimuthFwd, inv.distance, ell);
    REQUIRE_THAT(dir.lat2, WithinAbs(lat2, 1.0e-9));
    REQUIRE_THAT(dir.lon2, WithinAbs(lon2, 1.0e-9));
}

TEST_CASE("vincentyInverse: identical points give zero distance", "[geodesy][geodesic]")
{
    const auto ell = makeEllipsoid(EllipsoidModel::WGS84);
    const auto r = vincentyInverse(49.9, 14.8, 49.9, 14.8, ell);
    REQUIRE_THAT(r.distance, WithinAbs(0.0, 1.0e-6));
}

TEST_CASE("vincentyInverse: one degree along the equator", "[geodesy][geodesic]")
{
    const auto ell = makeEllipsoid(EllipsoidModel::WGS84);
    const auto r = vincentyInverse(0.0, 0.0, 0.0, 1.0, ell);
    // Arc of the equator circle with radius a.
    REQUIRE_THAT(r.distance,   WithinAbs(ell.a * std::numbers::pi / 180.0, 1.0e-3));
    REQUIRE_THAT(r.azimuthFwd, WithinAbs(90.0, 1.0e-9));
}

TEST_CASE("haversine: quarter meridian and symmetry", "[geodesy][geodesic]")
{
    const auto q = haversine(0.0, 0.0, 90.0, 0.0);
    REQUIRE_THAT(q.distance, WithinAbs(EARTH_RADIUS * std::numbers::pi / 2.0, 1.0e-3));
    REQUIRE_THAT(q.azimuthFwd, WithinAbs(0.0, 1.0e-9));

    const auto ab = haversine(49.9, 14.8, 48.15, 17.1);
    const auto ba = haversine(48.15, 17.1, 49.9, 14.8);
    REQUIRE_THAT(ab.distance, WithinAbs(ba.distance, 1.0e-6));
}

TEST_CASE("haversine agrees with Vincenty to about 0.5 percent", "[geodesy][geodesic]")
{
    const auto ell = makeEllipsoid(EllipsoidModel::WGS84);
    const auto v = vincentyInverse(49.9, 14.8, 48.15, 17.1, ell);
    const auto h = haversine(49.9, 14.8, 48.15, 17.1);
    REQUIRE(std::abs(v.distance - h.distance) / v.distance < 5.0e-3);
    // Both must use the same convention: azimuthRev points back to point 1.
    REQUIRE_THAT(v.azimuthFwd, WithinAbs(h.azimuthFwd, 0.5));
    REQUIRE_THAT(v.azimuthRev, WithinAbs(h.azimuthRev, 0.5));
}

TEST_CASE("vincentyInverse: reverse azimuth of a meridian arc points south", "[geodesy][geodesic]")
{
    const auto ell = makeEllipsoid(EllipsoidModel::WGS84);
    const auto r = vincentyInverse(40.0, 10.0, 50.0, 10.0, ell);
    REQUIRE_THAT(r.azimuthFwd, WithinAbs(0.0,   1.0e-9));
    REQUIRE_THAT(r.azimuthRev, WithinAbs(180.0, 1.0e-9));
}
