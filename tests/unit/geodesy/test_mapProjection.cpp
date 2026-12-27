#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <loki/core/exceptions.hpp>
#include <loki/geodesy/mapProjection.hpp>

#include <cmath>
#include <limits>
#include <numbers>
#include <string>
#include <vector>

using namespace loki::geodesy;
using Catch::Matchers::WithinAbs;
using loki::math::makeEllipsoid;

namespace {

ProjectionParameters laea(double lat0 = 52.0, double lon0 = 10.0)
{
    ProjectionParameters p;
    p.type          = ProjectionType::LAMBERT_AZIMUTHAL;
    p.name          = "LAEA";
    p.lat0          = lat0;
    p.lon0          = lon0;
    p.falseEasting  = 4321000.0;
    p.falseNorthing = 3210000.0;
    return p;
}

ProjectionParameters lcc(double lat1 = 35.0, double lat2 = 65.0, double lat0 = 52.0)
{
    ProjectionParameters p;
    p.type          = ProjectionType::LAMBERT_CONIC;
    p.name          = "LCC";
    p.lat0          = lat0;
    p.lon0          = 10.0;
    p.lat1          = lat1;
    p.lat2          = lat2;
    p.falseEasting  = 4000000.0;
    p.falseNorthing = 2800000.0;
    return p;
}

/// Coordinates and distortion computed with PROJ 9.8.1.
struct Reference {
    ProjectionParameters parameters;
    std::string          ellipsoid;
    double lat, lon;
    double easting, northing;
    double scaleMax, scaleMin, area, angular, convergence;
};

const std::vector<Reference> REFERENCES{
    {utmParameters(33, false), "WGS84", 48.15, 17.1, 656192.1149, 5335104.9361,
     0.99989976, 0.99989976, 0.99979954, 0.0, 1.5645922},
    {utmParameters(56, true), "WGS84", -33.9, 151.2, 333568.9410, 6247473.3368,
     0.99994147, 0.99994147, 0.99988295, 0.0, 1.0041720},
    {laea(), "GRS80", 48.15, 17.1, 4848628.5268, 2807216.4604,
     1.00128844, 0.99871322, 1.0, 0.14755, 5.3677326},
    {lcc(), "GRS80", 48.15, 17.1, 4509905.7202, 2410887.4124,
     0.96666470, 0.96666470, 0.93444065, 0.0, 5.5052094},
    {krovakParameters(), "Bessel", 48.15, 17.1, -574341.8275, -1280152.0231,
     1.00003212, 1.00003212, 1.00006425, 0.0, -5.7935383},
    {krovakParameters(), "Bessel", 50.95, 14.58, -718774.6366, -949558.9724,
     1.00004502, 1.00004502, 1.00009005, 0.0, -7.7074133},
};

} // namespace

TEST_CASE("projection: coordinates and distortion agree with PROJ", "[geodesy][projection]")
{
    for (const Reference& r : REFERENCES) {
        INFO(r.parameters.name);
        const MapProjection map(r.parameters, makeEllipsoid(r.ellipsoid));
        const MapPoint      m = map.forward(r.lat, r.lon);
        CHECK_THAT(m.easting, WithinAbs(r.easting, 1.0e-4));
        CHECK_THAT(m.northing, WithinAbs(r.northing, 1.0e-4));

        const ProjectionDistortion d = map.distortion(r.lat, r.lon);
        CHECK_THAT(d.scaleMax, WithinAbs(r.scaleMax, 5.0e-8));
        CHECK_THAT(d.scaleMin, WithinAbs(r.scaleMin, 5.0e-8));
        CHECK_THAT(d.areaScale, WithinAbs(r.area, 5.0e-8));
        CHECK_THAT(d.angularDeg, WithinAbs(r.angular, 1.0e-5));
        CHECK_THAT(d.convergenceDeg, WithinAbs(r.convergence, 1.0e-6));
    }
}

TEST_CASE("projection: inverse returns the point", "[geodesy][projection]")
{
    const auto ell = makeEllipsoid("WGS84");
    const std::vector<ProjectionParameters> maps{
        utmParameters(33, false), laea(), laea(90.0, 0.0), laea(-90.0, 0.0), laea(0.0, 10.0),
        lcc(), lcc(49.5, 49.5), lcc(-20.0, -60.0, -40.0)};
    for (const ProjectionParameters& p : maps) {
        const MapProjection map(p, ell);
        for (double lat = -80.0; lat <= 80.0; lat += 20.0) {
            for (double dLon = -30.0; dLon <= 30.0; dLon += 10.0) {
                INFO(p.name << " origin " << p.lat0 << ", point " << lat << ", " << dLon);
                const MapPoint  m = map.forward(lat, p.lon0 + dLon);
                const GeodPoint g = map.inverse(m.easting, m.northing);
                CHECK_THAT(g.lat, WithinAbs(lat, 1.0e-10));
                CHECK_THAT(g.lon, WithinAbs(p.lon0 + dLon, 1.0e-10));
            }
        }
        const GeodPoint origin = map.inverse(p.falseEasting, p.falseNorthing);
        CHECK_THAT(origin.lat, WithinAbs(p.lat0, 1.0e-10));
    }
}

TEST_CASE("projection: inverse of Krovak returns the point", "[geodesy][projection]")
{
    const MapProjection map(krovakParameters(), makeEllipsoid("Bessel"));
    for (double lat = 47.0; lat <= 52.0; lat += 1.0) {
        for (double lon = 12.0; lon <= 24.0; lon += 2.0) {
            const MapPoint  m = map.forward(lat, lon);
            const GeodPoint g = map.inverse(m.easting, m.northing);
            CHECK_THAT(g.lat, WithinAbs(lat, 1.0e-11));
            CHECK_THAT(g.lon, WithinAbs(lon, 1.0e-11));
        }
    }
    CHECK_THROWS_AS(map.forward(-20.0, 17.0), loki::DataException);
    CHECK_THROWS_AS(map.inverse(0.0, 0.0), loki::DataException);
    CHECK_THROWS_AS(map.inverse(5.0e6, 5.0e6), loki::DataException);
}

TEST_CASE("projection: Jacobian is the derivative of the coordinates", "[geodesy][projection]")
{
    constexpr double STEP = 1.0e-4;   // [deg]
    for (const Reference& r : REFERENCES) {
        INFO(r.parameters.name);
        const MapProjection map(r.parameters, makeEllipsoid(r.ellipsoid));
        const auto difference = [&](double dLat, double dLon) {
            const MapPoint a = map.forward(r.lat + dLat, r.lon + dLon);
            const MapPoint b = map.forward(r.lat - dLat, r.lon - dLon);
            const double   h = 2.0 * STEP * std::numbers::pi / 180.0;
            return Eigen::Vector2d((a.easting - b.easting) / h, (a.northing - b.northing) / h);
        };
        const Eigen::Matrix2d j = map.jacobian(r.lat, r.lon);
        CHECK((j.col(0) - difference(STEP, 0.0)).norm() < 1.0e-2);    // of 6.4e6 m/rad
        CHECK((j.col(1) - difference(0.0, STEP)).norm() < 1.0e-2);
    }
}

TEST_CASE("projection: longitudes across 180 deg", "[geodesy][projection]")
{
    const MapProjection map(utmParameters(1, false), makeEllipsoid("WGS84"));    // meridian -177
    const MapPoint      east = map.forward(10.0, 179.0);
    CHECK_THAT(map.forward(10.0, -181.0).easting, WithinAbs(east.easting, 1.0e-6));
    CHECK_THAT(map.inverse(east.easting, east.northing).lon, WithinAbs(179.0, 1.0e-10));
}

TEST_CASE("projection: UTM zones", "[geodesy][projection]")
{
    CHECK(utmZone(48.15, 17.1) == 33);
    CHECK(utmZone(48.7, 21.2) == 34);
    CHECK(utmZone(0.0, -180.0) == 1);
    CHECK(utmZone(0.0, 179.9) == 60);
    CHECK(utmZone(0.0, 197.1) == utmZone(0.0, -162.9));
    CHECK(utmZone(60.0, 5.0) == 32);      // Norway
    CHECK(utmZone(78.0, 10.0) == 33);     // Svalbard
    CHECK_THROWS_AS(utmParameters(0, false), loki::ConfigException);
    CHECK_THROWS_AS(utmParameters(61, false), loki::ConfigException);
}

TEST_CASE("projection: wrong parameters and points are refused", "[geodesy][projection]")
{
    const auto ell = makeEllipsoid("WGS84");
    CHECK_THROWS_AS(MapProjection(lcc(-30.0, 30.0), ell), loki::ConfigException);
    CHECK_THROWS_AS(MapProjection(lcc(90.0, 30.0), ell), loki::ConfigException);
    CHECK_THROWS_AS(MapProjection(laea(91.0), ell), loki::ConfigException);

    const MapProjection utm(utmParameters(33, false), ell);
    CHECK_THROWS_AS(utm.forward(90.0, 15.0), loki::DataException);
    CHECK_THROWS_AS(utm.forward(48.0, 100.0), loki::DataException);
    CHECK_THROWS_AS(utm.forward(std::numeric_limits<double>::quiet_NaN(), 15.0),
                    loki::DataException);
    CHECK_THROWS_AS(utm.inverse(48.0, 1.0e9), loki::DataException);
    CHECK_THROWS_AS(MapProjection(laea(), ell).forward(-52.0, -170.0), loki::DataException);
    CHECK_THROWS_AS(MapProjection(laea(), ell).inverse(1.0e9, 0.0), loki::DataException);
}
