#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <loki/core/exceptions.hpp>
#include <loki/geodesy/geodesicAccuracy.hpp>
#include <loki/geodesy/geodesicLine.hpp>
#include <loki/math/ellipsoid.hpp>

#include <cmath>
#include <limits>
#include <numbers>
#include <utility>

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
constexpr double DEG    = std::numbers::pi / 180.0;

} // namespace

TEST_CASE("geodesicInverse: Flinders Peak -> Buninyong reference", "[geodesy][geodesic]")
{
    const auto ell = makeEllipsoid(EllipsoidModel::GRS80);
    const auto r = geodesicInverse(FLINDERS_LAT, FLINDERS_LON, BUNINYONG_LAT, BUNINYONG_LON, ell);
    REQUIRE_THAT(r.distance,   WithinAbs(FB_DISTANCE, 1.0e-3));
    REQUIRE_THAT(r.azimuthFwd, WithinAbs(FB_AZ_FWD, 0.01 * ARCSEC));
    REQUIRE_THAT(r.azimuthRev, WithinAbs(FB_AZ_REV, 0.01 * ARCSEC));
}

TEST_CASE("geodesicDirect: Flinders Peak -> Buninyong reference", "[geodesy][geodesic]")
{
    const auto ell = makeEllipsoid(EllipsoidModel::GRS80);
    const auto r = geodesicDirect(FLINDERS_LAT, FLINDERS_LON, FB_AZ_FWD, FB_DISTANCE, ell);
    REQUIRE_THAT(r.lat2,       WithinAbs(BUNINYONG_LAT, 1.0e-4 * ARCSEC));
    REQUIRE_THAT(r.lon2,       WithinAbs(BUNINYONG_LON, 1.0e-4 * ARCSEC));
    REQUIRE_THAT(r.azimuthRev, WithinAbs(FB_AZ_REV, 0.01 * ARCSEC));
}

TEST_CASE("geodesicDirect inverts geodesicInverse, also around the Earth", "[geodesy][geodesic]")
{
    const auto ell = makeEllipsoid(EllipsoidModel::WGS84);
    const double lat1 = 48.15, lon1 = 17.1;
    for (const auto& [lat2, lon2] : {std::pair{49.0, 21.25}, {-33.87, 151.21}, {-47.9, -163.1},
                                     {48.15, 17.1001}, {0.0, -179.9}}) {
        const auto inv = geodesicInverse(lat1, lon1, lat2, lon2, ell);
        const auto dir = geodesicDirect(lat1, lon1, inv.azimuthFwd, inv.distance, ell);
        CHECK_THAT(dir.lat2, WithinAbs(lat2, 1.0e-12));
        CHECK_THAT(dir.lon2, WithinAbs(lon2, 1.0e-12));
        CHECK_THAT(dir.azimuthRev, WithinAbs(inv.azimuthRev, 1.0e-9));
    }
}

TEST_CASE("geodesicInverse: nearly antipodal points", "[geodesy][geodesic]")
{
    // Vincenty's iteration does not converge here. Reference: PROJ 9.8.1.
    const auto ell = makeEllipsoid(EllipsoidModel::WGS84);
    const auto r = geodesicInverse(0.0, 0.0, 0.5, 179.7, ell);
    REQUIRE_THAT(r.distance, WithinAbs(19944127.420750, 1.0e-6));
    REQUIRE_THAT(r.azimuthFwd, WithinAbs(15.5568827935, 1.0e-9));
}

TEST_CASE("geodesicInverse: another ellipsoid against PROJ", "[geodesy][geodesic]")
{
    const auto r = geodesicInverse(48.15, 17.1, 49.0, 21.25, makeEllipsoid(EllipsoidModel::BESSEL));
    REQUIRE_THAT(r.distance, WithinAbs(320405.751772, 1.0e-5));
    REQUIRE_THAT(r.azimuthFwd, WithinAbs(71.2978570617, 1.0e-9));
    REQUIRE_THAT(r.azimuthRev, WithinAbs(254.4103033156, 1.0e-9));
}

TEST_CASE("geodesicInverse: special lines", "[geodesy][geodesic]")
{
    const auto ell = makeEllipsoid(EllipsoidModel::WGS84);
    REQUIRE_THAT(geodesicInverse(49.9, 14.8, 49.9, 14.8, ell).distance, WithinAbs(0.0, 1.0e-9));

    const auto equator = geodesicInverse(0.0, 0.0, 0.0, 1.0, ell);
    REQUIRE_THAT(equator.distance,   WithinAbs(ell.a * std::numbers::pi / 180.0, 1.0e-8));
    REQUIRE_THAT(equator.azimuthFwd, WithinAbs(90.0, 1.0e-12));

    const auto meridian = geodesicInverse(40.0, 10.0, 50.0, 10.0, ell);
    REQUIRE_THAT(meridian.azimuthFwd, WithinAbs(0.0,   1.0e-12));
    REQUIRE_THAT(meridian.azimuthRev, WithinAbs(180.0, 1.0e-12));
    // Across the date line.
    REQUIRE_THAT(geodesicInverse(10.0, 179.0, 10.0, -179.0, ell).distance,
                 WithinAbs(geodesicInverse(10.0, 0.0, 10.0, 2.0, ell).distance, 1.0e-8));
}

TEST_CASE("Geodesics on the mean sphere are great circles", "[geodesy][geodesic]")
{
    const auto sphere = meanSphere();
    const auto q = geodesicInverse(0.0, 0.0, 90.0, 0.0, sphere);
    REQUIRE_THAT(q.distance, WithinAbs(sphere.a * std::numbers::pi / 2.0, 1.0e-7));

    // Haversine formula.
    const double lat1 = 49.9 * DEG, lat2 = 48.15 * DEG, dLon = 2.3 * DEG;
    const double h = std::pow(std::sin((lat2 - lat1) / 2.0), 2)
                   + std::cos(lat1) * std::cos(lat2) * std::pow(std::sin(dLon / 2.0), 2);
    REQUIRE_THAT(geodesicInverse(49.9, 14.8, 48.15, 17.1, sphere).distance,
                 WithinAbs(2.0 * sphere.a * std::asin(std::sqrt(h)), 1.0e-6));
}

TEST_CASE("Geodesics refuse invalid input", "[geodesy][geodesic]")
{
    const auto   ell = makeEllipsoid(EllipsoidModel::WGS84);
    const double nan = std::numeric_limits<double>::quiet_NaN();
    REQUIRE_THROWS_AS(geodesicInverse(91.0, 0.0, 0.0, 0.0, ell), loki::DataException);
    REQUIRE_THROWS_AS(geodesicInverse(0.0, 0.0, 0.0, nan, ell), loki::DataException);
    REQUIRE_THROWS_AS(geodesicDirect(0.0, 0.0, nan, 1.0, ell), loki::DataException);
}

// -----------------------------------------------------------------------------
//  Accuracy
// -----------------------------------------------------------------------------

namespace {

/// Point moved by metres on the ellipsoid.
std::pair<double, double> moved(double lat, double lon, double north, double east,
                                const loki::math::Ellipsoid& ell)
{
    return {lat + north / ell.M(lat * DEG) / DEG,
            lon + east / (ell.N(lat * DEG) * std::cos(lat * DEG)) / DEG};
}

/// Difference of two angles in radians.
double angleDifference(double aDeg, double bDeg)
{
    return std::remainder(aDeg - bDeg, 360.0) * DEG;
}

struct Line { double lat1, lon1, lat2, lon2; };

} // namespace

TEST_CASE("inverseJacobian agrees with numerical derivatives", "[geodesy][geodesic][accuracy]")
{
    const Line line = GENERATE(Line{48.15, 17.1, 48.16, 17.11}, Line{48.15, 17.1, 49.0, 21.25},
                               Line{48.15, 17.1, -33.87, 151.21}, Line{-70.0, 170.0, 65.0, -100.0},
                               Line{50.0, 10.0, 40.0, 10.0});
    const auto ell = GENERATE(makeEllipsoid(EllipsoidModel::WGS84), meanSphere());
    const auto [lat1, lon1, lat2, lon2] = line;

    const auto r = geodesicInverse(lat1, lon1, lat2, lon2, ell);
    const InverseJacobian j = inverseJacobian(r, lat1, lat2, ell);
    constexpr double H = 1.0;    // [m]
    for (int k = 0; k < 4; ++k) {
        const auto shifted = [&](double h) {
            const auto p = moved(lat1, lon1, k == 0 ? h : 0.0, k == 1 ? h : 0.0, ell);
            const auto q = moved(lat2, lon2, k == 2 ? h : 0.0, k == 3 ? h : 0.0, ell);
            return geodesicInverse(p.first, p.second, q.first, q.second, ell);
        };
        const auto a = shifted(H), b = shifted(-H);
        CAPTURE(line.lat2, line.lon2, k);
        CHECK_THAT(j(0, k), WithinAbs((a.distance - b.distance) / (2 * H), 1.0e-6));
        // The turn of a line is about 1 / distance for each metre.
        const double scale = 1.0 / r.distance + 1.0e-7;
        CHECK_THAT(j(1, k), WithinAbs(angleDifference(a.azimuthFwd, b.azimuthFwd) / (2 * H),
                                      1.0e-5 * scale));
        CHECK_THAT(j(2, k), WithinAbs(angleDifference(a.azimuthRev, b.azimuthRev) / (2 * H),
                                      1.0e-5 * scale));
    }
}

TEST_CASE("directJacobian agrees with numerical derivatives", "[geodesy][geodesic][accuracy]")
{
    const double azimuth  = GENERATE(0.0, 77.0, 253.5);
    const double distance = GENERATE(1500.0, 3.0e5, 1.5e7);
    const auto   ell      = makeEllipsoid(EllipsoidModel::WGS84);
    const double lat = 48.15, lon = 17.1;

    const auto r = geodesicDirect(lat, lon, azimuth, distance, ell);
    const DirectJacobian j = directJacobian(r, lat, azimuth, ell);
    const double m = ell.M(r.lat2 * DEG), n = ell.N(r.lat2 * DEG) * std::cos(r.lat2 * DEG);
    const double steps[] = {1.0, 1.0, 1.0e-6, 1.0};
    for (int k = 0; k < 4; ++k) {
        const double step    = steps[k];
        const auto   shifted = [&](double h) {
            const auto p = moved(lat, lon, k == 0 ? h : 0.0, k == 1 ? h : 0.0, ell);
            return geodesicDirect(p.first, p.second, azimuth + (k == 2 ? h / DEG : 0.0),
                                  distance + (k == 3 ? h : 0.0), ell);
        };
        const auto   a = shifted(step), b = shifted(-step);
        const double tolerance = k == 2 ? 1.0e-5 * distance : 1.0e-6;
        CAPTURE(azimuth, distance, k);
        CHECK_THAT(j(0, k), WithinAbs(angleDifference(a.lat2, b.lat2) * m / (2 * step), tolerance));
        CHECK_THAT(j(1, k), WithinAbs(angleDifference(a.lon2, b.lon2) * n / (2 * step), tolerance));
    }
}

TEST_CASE("Accuracy does not exist for identical points and at a pole",
          "[geodesy][geodesic][accuracy]")
{
    const auto ell = makeEllipsoid(EllipsoidModel::WGS84);
    REQUIRE_THROWS_AS(inverseJacobian(geodesicInverse(49.0, 15.0, 49.0, 15.0, ell), 49.0, 49.0, ell),
                      loki::DataException);
    REQUIRE_THROWS_AS(directJacobian(geodesicDirect(90.0, 0.0, 10.0, 1.0e5, ell), 90.0, 10.0, ell),
                      loki::DataException);
}
