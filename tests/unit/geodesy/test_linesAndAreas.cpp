#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <loki/core/exceptions.hpp>
#include <loki/geodesy/geodesicPolygon.hpp>
#include <loki/geodesy/geodesyAnalyzer.hpp>
#include <loki/geodesy/geodesyConfigLoader.hpp>
#include <loki/geodesy/loxodrome.hpp>
#include <loki/geodesy/mapProjection.hpp>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <vector>

using namespace loki;
using namespace loki::geodesy;
using loki::math::EllipsoidModel;
using loki::math::makeEllipsoid;
using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinRel;

namespace {

constexpr double DEG = std::numbers::pi / 180.0;

const std::vector<GeodPoint> QUADRILATERAL{
    {48.70, 19.10, 400.0}, {48.70, 19.18, 400.0}, {48.74, 19.19, 400.0}, {48.75, 19.12, 400.0}};

GeodesyAppConfig config(const std::string& task)
{
    GeodesyAppConfig cfg;
    cfg.geodesy.task              = task;
    cfg.geodesy.ellipsoid         = "GRS80";
    cfg.geodesy.input.coordSystem = "geod";
    cfg.geodesy.angleUnit         = "length";
    return cfg;
}

io::GeodesyLoadResult dataset(const std::vector<GeodPoint>& points)
{
    io::GeodesyLoadResult r;
    for (const GeodPoint& p : points) r.positions.push_back(Eigen::Vector3d(p.lat, p.lon, p.h));
    return r;
}

} // namespace

// -----------------------------------------------------------------------------
//  Loxodrome
// -----------------------------------------------------------------------------

TEST_CASE("Loxodrome: length and azimuth against numerical integration", "[geodesy][loxodrome]")
{
    // Reference: integrals of the meridian arc and the isometric latitude with 30 digits.
    const Loxodrome l(48.15, 17.11, 35.68, 139.69, makeEllipsoid(EllipsoidModel::GRS80));
    CHECK_THAT(l.length(),     WithinAbs(10210836.7146564, 1.0e-6));
    CHECK_THAT(l.azimuthDeg(), WithinAbs(97.7960358712165, 1.0e-11));
}

TEST_CASE("Loxodrome: special directions", "[geodesy][loxodrome]")
{
    const auto ell = makeEllipsoid(EllipsoidModel::GRS80);

    const Loxodrome meridian(40.0, 10.0, 50.0, 10.0, ell);
    CHECK_THAT(meridian.length(),
               WithinAbs(geodesicInverse(40.0, 10.0, 50.0, 10.0, ell).distance, 1.0e-8));
    CHECK_THAT(meridian.azimuthDeg(), WithinAbs(0.0, 1.0e-12));

    // Along a parallel, across the date line to the west.
    const Loxodrome parallel(60.0, -170.0, 60.0, 160.0, ell);
    CHECK_THAT(parallel.length(),
               WithinAbs(30.0 * DEG * ell.N(60.0 * DEG) * std::cos(60.0 * DEG), 1.0e-7));
    CHECK_THAT(parallel.azimuthDeg(), WithinAbs(270.0, 1.0e-12));
    CHECK_THAT(std::abs(parallel.point(1.0).lon), WithinAbs(160.0, 1.0e-12));
    CHECK_THAT(std::abs(parallel.point(1.0 / 3.0).lon), WithinAbs(180.0, 1.0e-12));

    const Loxodrome toPole(80.0, 10.0, 90.0, 120.0, ell);
    CHECK_THAT(toPole.length(),
               WithinAbs(geodesicInverse(80.0, 0.0, 90.0, 0.0, ell).distance, 1.0e-6));
    CHECK_THAT(toPole.azimuthDeg(), WithinAbs(0.0, 1.0e-12));
    CHECK_THAT(toPole.point(0.5).lon, WithinAbs(10.0, 1.0e-12));
    const Loxodrome fromPole(90.0, 120.0, 80.0, 10.0, ell);
    CHECK_THAT(fromPole.azimuthDeg(), WithinAbs(180.0, 1.0e-12));
    CHECK_THAT(fromPole.point(0.5).lat, WithinAbs(toPole.point(0.5).lat, 1.0e-10));
    CHECK_THAT(fromPole.point(0.5).lon, WithinAbs(10.0, 1.0e-12));

    CHECK_THAT(Loxodrome(48.0, 17.0, 48.0, 17.0, ell).length(), WithinAbs(0.0, 1.0e-12));
    CHECK_THROWS_AS(Loxodrome(91.0, 0.0, 0.0, 0.0, ell), DataException);
    CHECK_THROWS_AS(parallel.point(1.5), DataException);
}

TEST_CASE("Loxodrome: digits are kept close to a parallel", "[geodesy][loxodrome]")
{
    const auto   ell  = makeEllipsoid(EllipsoidModel::GRS80);
    const double dLat = GENERATE(1.0e-12, 1.0e-9, 1.0e-6, 0.05729, 0.05731);
    const Loxodrome line(50.0, 10.0, 50.0 + dLat, 90.0, ell);
    // The parallel halfway is a very good approximation of such a line.
    const double lat      = (50.0 + dLat / 2.0) * DEG;
    const double parallel = 80.0 * DEG * ell.N(lat) * std::cos(lat);
    CHECK_THAT(line.length(), WithinRel(std::hypot(parallel, dLat * DEG * ell.M(lat)), 1.0e-6));
    // Both halves have the same length.
    const LoxodromePoint half = line.point(0.5);
    CHECK_THAT(half.lon, WithinAbs(50.0, 40.0 * dLat * DEG + 1.0e-9));
    if (dLat > 1.0e-3) {
        CHECK_THAT(Loxodrome(50.0, 10.0, half.lat, half.lon, ell).length(),
                   WithinAbs(line.length() / 2.0, 1.0e-3));
    }
}

TEST_CASE("Loxodrome is never shorter than the geodesic", "[geodesy][loxodrome]")
{
    auto cfg = config("line");
    cfg.geodesy.linePoints     = 11;
    cfg.geodesy.distanceMethod = GENERATE("karney", "haversine");
    const auto r = GeodesyAnalyzer(cfg).compute(
        dataset({{48.15, 17.11, 0.0}, {35.68, 139.69, 0.0}, {-33.9, 151.2, 0.0}, {-33.9, -70.7, 0.0}}));
    REQUIRE(r.comparisons.size() == 3);
    for (const LineComparison& l : r.comparisons) {
        CHECK(l.loxodromeLength > l.geodesic.distance);
        REQUIRE(l.points.size() == 11);
        CHECK_THAT(l.points.back().geodesicLat, WithinAbs(l.points.back().loxodromeLat, 1.0e-10));
        CHECK_THAT(std::remainder(l.points.back().geodesicLon - l.points.back().loxodromeLon, 360.0),
                   WithinAbs(0.0, 1.0e-10));
    }
}

// -----------------------------------------------------------------------------
//  Polygon
// -----------------------------------------------------------------------------

TEST_CASE("Polygon: area and perimeter against PROJ", "[geodesy][polygon]")
{
    const auto ell = makeEllipsoid(EllipsoidModel::GRS80);
    const auto p   = geodesicPolygon(QUADRILATERAL, ell);
    CHECK_THAT(p.area,      WithinAbs(28228629.5222, 1.0e-2));
    CHECK_THAT(p.perimeter, WithinAbs(21415.9325515, 1.0e-6));
    CHECK_FALSE(p.clockwise);

    auto reversed = QUADRILATERAL;
    std::reverse(reversed.begin(), reversed.end());
    const auto q = geodesicPolygon(reversed, ell);
    CHECK_THAT(q.area, WithinAbs(p.area, 1.0e-3));
    CHECK(q.clockwise);
}

TEST_CASE("Polygon: one eighth of the Earth", "[geodesy][polygon]")
{
    const std::vector<GeodPoint> octant{{0.0, 0.0, 0.0}, {0.0, 90.0, 0.0}, {90.0, 0.0, 0.0}};
    const auto sphere = meanSphere();
    CHECK_THAT(geodesicPolygon(octant, sphere).area,
               WithinRel(std::numbers::pi / 2.0 * sphere.a * sphere.a, 1.0e-12));

    // Surface of the ellipsoid: 2 pi a^2 (1 + (1 - e^2) / e atanh e).
    const auto   ell     = makeEllipsoid(EllipsoidModel::GRS80);
    const double surface = 2.0 * std::numbers::pi * ell.a * ell.a
                         * (1.0 + (1.0 - ell.eSq) / ell.e * std::atanh(ell.e));
    CHECK_THAT(geodesicPolygon(octant, ell).area, WithinRel(surface / 8.0, 1.0e-12));
}

TEST_CASE("polygonJacobian agrees with numerical derivatives", "[geodesy][polygon][accuracy]")
{
    const auto   ell  = makeEllipsoid(EllipsoidModel::GRS80);
    const double size = GENERATE(1.0, 100.0);          // sides of about 5 km and 500 km
    const bool   turn = GENERATE(false, true);
    std::vector<GeodPoint> v;
    for (const GeodPoint& p : QUADRILATERAL) {
        v.push_back({48.7 + size * (p.lat - 48.7), 19.1 + size * (p.lon - 19.1), 0.0});
    }
    if (turn) std::reverse(v.begin(), v.end());

    const auto   p     = geodesicPolygon(v, ell);
    const auto   j     = polygonJacobian(p, v, ell);
    const double scale = j.leftCols<2>().cwiseAbs().maxCoeff();
    constexpr double H = 1.0;     // [m]
    for (std::size_t i = 0; i < v.size(); ++i) {
        for (int k = 0; k < 2; ++k) {
            const auto moved = [&](double h) {
                auto         w   = v;
                const double lat = v[i].lat * DEG;
                if (k == 0) w[i].lat += h / ell.M(lat) / DEG;
                else        w[i].lon += h / (ell.N(lat) * std::cos(lat)) / DEG;
                return geodesicPolygon(w, ell);
            };
            const auto a = moved(H), b = moved(-H);
            const auto row = static_cast<Eigen::Index>(i);
            CHECK_THAT(j(row, k), WithinAbs((a.area - b.area) / (2.0 * H), 0.01 * scale));
            CHECK_THAT(j(row, k + 2), WithinAbs((a.perimeter - b.perimeter) / (2.0 * H), 1.0e-5));
        }
    }
}

TEST_CASE("Polygon: accuracy of a square", "[geodesy][polygon][accuracy]")
{
    // Side s and independent errors m of each coordinate: s_A = m s sqrt(2), s_P = 2 sqrt(2) m.
    const auto   ell = makeEllipsoid(EllipsoidModel::GRS80);
    const double s = 100.0, m = 0.02, lat = 48.7 * DEG;
    const double dLat = s / ell.M(lat) / DEG, dLon = s / (ell.N(lat) * std::cos(lat)) / DEG;
    auto square = dataset({{48.7, 19.1, 0.0}, {48.7, 19.1 + dLon, 0.0}, {48.7 + dLat, 19.1 + dLon, 0.0},
                        {48.7 + dLat, 19.1, 0.0}});
    square.covariances.assign(4, Eigen::Matrix3d::Identity() * m * m);
    const auto r = GeodesyAnalyzer(config("polygon")).compute(square).polygon.value();
    CHECK_THAT(r.polygon.area,   WithinRel(s * s, 1.0e-4));
    CHECK_THAT(r.sigmaArea,      WithinRel(m * s * std::sqrt(2.0), 1.0e-3));
    CHECK_THAT(r.sigmaPerimeter, WithinRel(2.0 * std::sqrt(2.0) * m, 1.0e-3));
}

TEST_CASE("Polygon: area on a map follows the scale of the map", "[geodesy][polygon]")
{
    auto cfg = config("polygon");
    auto closed = QUADRILATERAL;
    closed.push_back(closed.front());                 // a repeated first vertex is accepted
    const auto area = [&](const std::string& plane) {
        cfg.geodesy.polygonPlane = plane;
        const auto r = GeodesyAnalyzer(cfg).compute(dataset(closed));
        CHECK(r.points.size() == 4);
        return r.polygon->planeArea / r.polygon->polygon.area - 1.0;
    };
    const auto ell = makeEllipsoid(EllipsoidModel::GRS80);
    const MapProjection utm(utmParameters(34, false), ell);
    CHECK_THAT(area("utm"), WithinAbs(utm.distortion(48.7225, 19.1475).areaScale - 1.0, 5.0e-6));
    CHECK_THAT(area("laea"), WithinAbs(0.0, 5.0e-6));          // equal-area projection
    CHECK(area("none") == -1.0);
}

TEST_CASE("Polygon: wrong input", "[geodesy][polygon]")
{
    CHECK(crossedSides(QUADRILATERAL).empty());
    const auto crossed =
        crossedSides({QUADRILATERAL[0], QUADRILATERAL[2], QUADRILATERAL[1], QUADRILATERAL[3]});
    REQUIRE(crossed.size() == 1);
    CHECK(crossed[0].first == 0);
    CHECK(crossed[0].second == 2);
    // Across the date line.
    CHECK(crossedSides({{0, 179, 0}, {0, -179, 0}, {1, -179, 0}, {1, 179, 0}}).empty());

    CHECK_THROWS_AS(GeodesyAnalyzer(config("polygon")).compute(dataset({{1, 1, 0}, {2, 2, 0}, {1, 1, 0}})),
                    DataException);
    CHECK_THAT(planeArea({{0, 0}, {2, 0}, {2, 3}, {0, 3}}), WithinAbs(6.0, 1.0e-12));
}

TEST_CASE("GeodesyConfigLoader: lines and polygons", "[geodesy][config]")
{
    nlohmann::json j = {{"task", "polygon"},
                        {"ellipsoid", "GRS80"},
                        {"line", {{"points", 5}}},
                        {"polygon", {{"plane", "jtsk_sk"}}},
                        {"input", {{"file", "a.csv"}, {"coord_system", "geod"}}}};
    CHECK(GeodesyConfigLoader::parse(j).polygonPlane == "jtsk_sk");
    CHECK(GeodesyConfigLoader::parse(j).linePoints == 5);
    j["ellipsoid"] = "Bessel";
    CHECK_THROWS_AS(GeodesyConfigLoader::parse(j), ConfigException);
    j["polygon"]["plane"] = "mercator";
    CHECK_THROWS_AS(GeodesyConfigLoader::parse(j), ConfigException);
    j["polygon"]["plane"] = "utm";
    j["line"]["points"]   = 1;
    CHECK_THROWS_AS(GeodesyConfigLoader::parse(j), ConfigException);
}
