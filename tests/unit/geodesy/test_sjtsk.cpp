#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <loki/core/exceptions.hpp>
#include <loki/geodesy/sjtsk.hpp>
#include <loki/geodesy/transformAnalyzer.hpp>
#include <loki/geodesy/transformConfigLoader.hpp>

#include <nlohmann/json.hpp>

#include <cmath>
#include <filesystem>
#include <fstream>
#include <string>
#include <tuple>
#include <vector>

using namespace loki::geodesy;
using Catch::Matchers::ContainsSubstring;
using Catch::Matchers::WithinAbs;
using nlohmann::json;

namespace {

/// Computed with PROJ 9.8.1 from the official keys and grids: helmert (with +exact
/// for Slovakia), krovak or mod_krovak, hgridshift or gridshift, vgridshift.
struct Reference {
    JtskRealisation realisation;
    GeodPoint       etrs89;
    double          y, x;
};

const std::vector<Reference> PLANE{
    {JtskRealisation::SK, {48.15, 17.10, 200.0}, 574239.51894, 1280109.80799},
    {JtskRealisation::SK, {49.18, 20.13, 2500.0}, 342522.26888, 1184092.06787},
    {JtskRealisation::SK, {48.40, 22.10, 150.0}, 202161.95786, 1277735.39186},
    {JtskRealisation::SK_JTSK03, {48.15, 17.10, 200.0}, 574240.94330, 1280109.41813},
    {JtskRealisation::SK_JTSK03, {49.18, 20.13, 2500.0}, 342521.73810, 1184091.94588},
    {JtskRealisation::CZ, {50.0875, 14.4214, 235.0}, 742798.70491, 1043010.51235},
    {JtskRealisation::CZ, {49.55, 18.45, 1300.0}, 461246.86762, 1134229.02902},
};

json configJson()
{
    return json::parse(R"({"output_system": "jtsk", "height": {"output": "bpv_sk"},
                           "input": {"file": "a.csv", "coord_system": "ecef"}})");
}

} // namespace

TEST_CASE("S-JTSK: plane coordinates agree with PROJ", "[geodesy][sjtsk]")
{
    for (const Reference& r : PLANE) {
        const SjtskSystem yx(r.realisation, false);
        INFO(yx.name() << " " << r.etrs89.lat);
        const Eigen::Vector2d p = yx.forward(r.etrs89);
        CHECK_THAT(p(0), WithinAbs(r.y, 2.0e-5));
        CHECK_THAT(p(1), WithinAbs(r.x, 2.0e-5));
        CHECK(SjtskSystem(r.realisation, true).forward(r.etrs89) == -p);
    }
}

TEST_CASE("S-JTSK: the example of the Czech method within the accuracy", "[geodesy][sjtsk]")
{
    // Point 01100080 of VUGTK 2010; the correction table has been updated since then.
    const GeodPoint       g{50.0 + 57.0 / 60.0 + 8.39357 / 3600.0,
                            14.0 + 34.0 / 60.0 + 51.15474 / 3600.0, 460.095};
    const Eigen::Vector2d p = SjtskSystem(JtskRealisation::CZ, false).forward(g);
    CHECK_THAT(p(0), WithinAbs(718583.293, 0.035));
    CHECK_THAT(p(1), WithinAbs(949224.484, 0.035));
    CHECK_THAT(g.h - HeightSystem(HeightReference::BPV_CZ).anomaly(g.lat, g.lon),
               WithinAbs(416.88, 0.005));
}

TEST_CASE("S-JTSK: the inverse returns the point", "[geodesy][sjtsk]")
{
    for (const Reference& r : PLANE) {
        for (const bool eastNorth : {false, true}) {
            const SjtskSystem s(r.realisation, eastNorth);
            const GeodPoint   g = s.inverse(s.forward(r.etrs89), r.etrs89.h);
            CHECK_THAT(g.lat, WithinAbs(r.etrs89.lat, 1.0e-11));
            CHECK_THAT(g.lon, WithinAbs(r.etrs89.lon, 1.0e-11));
            CHECK(g.h == r.etrs89.h);
        }
    }
}

TEST_CASE("S-JTSK: the height moves only the Czech coordinates", "[geodesy][sjtsk]")
{
    const auto moved = [](JtskRealisation realisation, GeodPoint g) {
        const SjtskSystem     s(realisation, false);
        const Eigen::Vector2d p = s.forward(g);
        g.h += 1000.0;
        return (s.forward(g) - p).norm();
    };
    CHECK(moved(JtskRealisation::SK, {48.15, 17.1, 200.0}) == 0.0);
    const double cz = moved(JtskRealisation::CZ, {50.0, 14.4, 200.0});
    CHECK(cz > 1.0e-3);
    CHECK(cz < 0.05);
}

TEST_CASE("S-JTSK: Jacobian is the derivative of the coordinates", "[geodesy][sjtsk]")
{
    constexpr double STEP = 1.0e-4;   // [deg]
    for (const Reference& r : PLANE) {
        const SjtskSystem s(r.realisation, false);
        const auto        at = [&](double dLat, double dLon, double dH) {
            return s.forward({r.etrs89.lat + dLat, r.etrs89.lon + dLon, r.etrs89.h + dH});
        };
        const Eigen::Matrix3d j = s.jacobian(r.etrs89);
        // The neglected gradient of the grids is below 1e-3 of 1.1e5 m/deg.
        CHECK((j.block<2, 1>(0, 0) - (at(STEP, 0, 0) - at(-STEP, 0, 0)) / (2 * STEP)).norm() < 100.0);
        CHECK((j.block<2, 1>(0, 1) - (at(0, STEP, 0) - at(0, -STEP, 0)) / (2 * STEP)).norm() < 100.0);
        CHECK((j.block<2, 1>(0, 2) - (at(0, 0, 100) - at(0, 0, -100)) / 200.0).norm() < 1.0e-6);
    }
}

TEST_CASE("S-JTSK: scale and height factor give the length on the map", "[geodesy][sjtsk]")
{
    const auto grs80 = loki::math::makeEllipsoid("GRS80");
    // JTSK03 has no grid; the Czech table deforms the network by tens of ppm.
    for (const auto& [realisation, g, tolerance] :
         {std::tuple{JtskRealisation::SK_JTSK03, GeodPoint{49.18, 20.13, 2500.0}, 1.0e-6},
          std::tuple{JtskRealisation::CZ, GeodPoint{50.0875, 14.4214, 235.0}, 5.0e-5}}) {
        const SjtskSystem s(realisation, false);
        GeodPoint         a = g, b = g;
        a.lat -= 0.001;
        b.lat += 0.001;
        const EcefPoint p = geod2ecef(a, grs80), q = geod2ecef(b, grs80);
        const double    ground = std::hypot(p.x - q.x, p.y - q.y, p.z - q.z);
        const double    map    = (s.forward(a) - s.forward(b)).norm();
        CHECK_THAT(s.distortion(g).scaleMax * s.heightFactor(g), WithinAbs(map / ground, tolerance));
    }
}

TEST_CASE("heights: anomalies agree with PROJ", "[geodesy][sjtsk]")
{
    const auto height = [](HeightReference reference, const GeodPoint& g) {
        return g.h - HeightSystem(reference).anomaly(g.lat, g.lon);
    };
    CHECK_THAT(height(HeightReference::BPV_SK, {48.15, 17.1, 200.0}), WithinAbs(156.09650, 1e-5));
    CHECK_THAT(height(HeightReference::BPV_SK, {48.4, 22.1, 150.0}), WithinAbs(110.91050, 1e-5));
    CHECK_THAT(height(HeightReference::EVRF2007_SK, {49.18, 20.13, 2500.0}),
               WithinAbs(2457.39869, 1e-5));
    CHECK_THAT(height(HeightReference::BPV_CZ, {50.0875, 14.4214, 235.0}),
               WithinAbs(190.11072, 1e-5));
}

TEST_CASE("S-JTSK: points outside the grids and damaged files are refused", "[geodesy][sjtsk]")
{
    CHECK_THROWS_AS(SjtskSystem(JtskRealisation::SK, false).forward({50.0, 14.4, 0.0}),
                    loki::DataException);
    CHECK_THROWS_AS(SjtskSystem(JtskRealisation::CZ, false).forward({47.0, 14.4, 0.0}),
                    loki::DataException);
    CHECK_THROWS_AS(HeightSystem(HeightReference::BPV_SK).anomaly(52.0, 19.0), loki::DataException);
    CHECK_THROWS_AS(findGrid("no_such_grid.tif"), loki::FileNotFoundException);

    const auto path = std::filesystem::temp_directory_path() / "loki_test_grid.tif";
    const auto good = findGrid("sk_gku_JTSK03_to_JTSK.tif");
    for (const std::uintmax_t size : {0, 100, 5000}) {
        std::filesystem::copy_file(good, path, std::filesystem::copy_options::overwrite_existing);
        std::filesystem::resize_file(path, size);
        CHECK_THROWS_AS(GeodeticGrid(path), loki::ParseException);
    }
    std::filesystem::remove(path);
}

TEST_CASE("transform: ECEF to S-JTSK with Bpv heights and back", "[geodesy][sjtsk]")
{
    const auto run = [](const json& config, const loki::io::GeodesyLoadResult& in) {
        loki::TransformAppConfig cfg;
        cfg.transform = loki::TransformConfigLoader::parse(config);
        return TransformAnalyzer(cfg).convert(in);
    };
    const EcefPoint e = geod2ecef({48.15, 17.1, 200.0}, loki::math::makeEllipsoid("GRS80"));
    loki::io::GeodesyLoadResult in;
    in.positions.push_back(Eigen::Vector3d(e.x, e.y, e.z));
    in.covariances.push_back(Eigen::Vector3d(4.0e-4, 1.0e-4, 9.0e-4).asDiagonal());

    json there = configJson();
    there["ellipsoid"] = "GRS80";
    const TransformedPoint p = run(there, in).points[0];
    CHECK_THAT(p.outputPosition(0), WithinAbs(574239.51894, 2.0e-5));
    CHECK_THAT(p.outputPosition(1), WithinAbs(1280109.80799, 2.0e-5));
    CHECK_THAT(p.outputPosition(2), WithinAbs(156.09650, 1.0e-5));
    CHECK(p.check->covariancePValue > 0.001);

    json back = there;
    back["output_system"]         = "ecef";
    back["input"]["coord_system"] = "jtsk";
    back["height"]                = {{"input", "bpv_sk"}};
    in.positions[0]   = p.outputPosition;
    in.covariances[0] = p.outputCovariance;
    const TransformedPoint q = run(back, in).points[0];
    CHECK((q.outputPosition - Eigen::Vector3d(e.x, e.y, e.z)).norm() < 1.0e-6);
    CHECK_THAT(q.outputCovariance(2, 2), WithinAbs(9.0e-4, 1.0e-8));
    CHECK_THAT(q.outputCovariance(0, 1), WithinAbs(0.0, 1.0e-8));
}

TEST_CASE("Config: S-JTSK and national heights are checked", "[geodesy][sjtsk]")
{
    const auto fails = [](const json& patch, const std::string& text) {
        json j = configJson();
        j.merge_patch(patch);
        CHECK_THROWS_WITH(loki::TransformConfigLoader::parse(j), ContainsSubstring(text));
    };
    CHECK(loki::TransformConfigLoader::parse(configJson()).jtsk.realisation == "sk");
    fails({{"jtsk", {{"realisation", "pl"}}}}, "sk, sk_jtsk03, cz");
    fails({{"jtsk", {{"axes", "xy"}}}}, "yx, en");
    fails({{"height", {{"input", "bpv_sk"}}}}, "cannot be used with the system 'ecef'");
    fails({{"ellipsoid", "Bessel"}}, "GRS80 or WGS84");
    fails({{"frame", {{"input", "ITRF2020"}, {"output", "ETRF2020"}, {"epoch", 2024.0}}}},
          "must be ETRF2000");
}
