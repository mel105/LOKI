#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <loki/core/exceptions.hpp>
#include <loki/gnss/gnssUtils.hpp>
#include <loki/gnss/ionexFile.hpp>
#include <loki/gnss/tecMapper.hpp>

#include <cmath>
#include <filesystem>
#include <fstream>

using namespace loki;
using namespace loki::gnss;
using Catch::Matchers::WithinAbs;

namespace {

/// A bend in both directions, 20 to 35 TECU over Europe.
double truth(double lat, double lon, double hour)
{
    return 25.0 - 0.4 * (lat - 50.0) + 2.0 * std::sin(0.15 * lon) * std::cos(0.12 * (lat - 50.0)) + 0.5 * hour;
}

GpsTime at(double hour) { return shiftTime(gpsTimeFromCalendar(2024, 3, 1, 0, 0, 0.0), 3600.0 * hour); }

/// Station with 9 signals around it, samples every 5 minutes from 1:00 to 3:00.
StationTecResult station(double lat, double lon, double error = 0.0)
{
    StationTecResult out;
    out.latDeg = lat;
    out.lonDeg = lon;
    for (int k = 0; k < 9; ++k) {
        TecArc arc;
        arc.satellite = "G0" + std::to_string(k + 1);
        arc.start     = at(1.0);
        arc.end       = at(3.0);
        for (int i = 0; i <= 24; ++i) {
            TecSample s;
            s.time          = at(1.0 + i / 12.0);
            s.pierce.latDeg = lat + 2.5 * (k % 3 - 1) + 0.03 * i;
            s.pierce.lonDeg = lon + 4.0 * (k / 3 - 1) + 0.05 * i;
            s.vtecTecu      = truth(s.pierce.latDeg, s.pierce.lonDeg, 1.0 + i / 12.0) + error;
            arc.samples.push_back(s);
        }
        out.arcs.push_back(arc);
    }
    return out;
}

struct Network {
    std::vector<StationTecResult> tec{station(50, 15), station(54, 10), station(46, 12), station(51, 5), station(48, 22)};

    [[nodiscard]] std::vector<TecStation> list() const
    {
        std::vector<TecStation> out;
        for (std::size_t i = 0; i < tec.size(); ++i) out.push_back({"S" + std::to_string(i), &tec[i]});
        return out;
    }
};

IonoMapConfig area()
{
    IonoMapConfig c;
    c.southDeg = 44.0;
    c.northDeg = 56.0;
    c.westDeg  = 0.0;
    c.eastDeg  = 26.0;
    return c;
}

constexpr double GAP = 450.0;

} // namespace

TEST_CASE("TEC map: every method finds a known ionosphere", "[gnss][iono]")
{
    const Network   n;
    const TecMapper m(n.list(), {at(1.0), at(2.02), at(3.0)}, area(), GAP);
    REQUIRE(m.epochs().size() == 3);
    REQUIRE(m.epochs()[1].points.size() == 45);
    for (std::size_t k = 0; k < 3; ++k) {
        // Between samples the points are interpolated in time.
        const double hour = k == 0 ? 1.0 : k == 1 ? 2.02 : 3.0;
        for (const auto& p : m.epochs()[k].points) {
            CHECK_THAT(p.vtecTecu, WithinAbs(truth(p.pierce.latDeg, p.pierce.lonDeg, hour), 1e-3));
            CHECK(p.used);
        }
        for (const auto& [lat, lon] : {std::pair{50.0, 12.0}, {47.0, 18.0}, {53.0, 7.0}}) {
            CHECK_THAT(m.at(k, lat, lon, TecMethod::IDW).vtecTecu, WithinAbs(truth(lat, lon, hour), 1.0));
            CHECK_THAT(m.at(k, lat, lon, TecMethod::TPS).vtecTecu, WithinAbs(truth(lat, lon, hour), 0.25));
            const TecValue v = m.at(k, lat, lon, TecMethod::KRIGING);
            CHECK_THAT(v.vtecTecu, WithinAbs(truth(lat, lon, hour), 0.25));
            CHECK(v.sigmaTecu > 0.0);
        }
    }
    // Too far from every signal nothing is made up.
    CHECK(std::isnan(m.at(0, 30.0, 12.0, TecMethod::KRIGING).vtecTecu));
    CHECK(std::isnan(m.at(0, 50.0, 12.0, TecMethod::TPS).sigmaTecu));
}

TEST_CASE("TEC map: whole stations are left out", "[gnss][iono]")
{
    Network n;
    // A wrong bias of one receiver must not help itself in the check.
    n.tec[0]        = station(50, 15, 2.0);
    const TecMapper m(n.list(), {at(2.0)}, area(), GAP);
    for (const auto method : TEC_METHODS) {
        const auto values = m.withoutStation(0, method);
        REQUIRE(values.size() == 45);
        double sum = 0.0;
        for (std::size_t i = 0; i < 9; ++i) {
            REQUIRE(m.epochs()[0].points[i].station == 0);
            sum += m.epochs()[0].points[i].vtecTecu - values[i];
        }
        CHECK_THAT(sum / 9.0, WithinAbs(2.0, 0.4));
    }
    const auto same = m.withoutStationIdw(0, 2.0), other = m.withoutStationIdw(0, 4.0);
    CHECK(same[20] == m.withoutStation(0, TecMethod::IDW)[20]);
    CHECK(same[20] != other[20]);
}

TEST_CASE("TEC map: filter of extreme values", "[gnss][iono]")
{
    Network n;
    for (auto& s : n.tec[1].arcs[4].samples) s.vtecTecu += 12.0;
    auto c = area();
    const auto leftOut = [&](const std::string& filter) {
        c.filter = filter;
        const TecMapper m(n.list(), {at(2.0)}, c, GAP);
        std::vector<std::size_t> out;
        for (std::size_t i = 0; i < m.epochs()[0].points.size(); ++i)
            if (!m.epochs()[0].points[i].used) out.push_back(i);
        return out;
    };
    CHECK(leftOut("none").empty());
    CHECK(leftOut("robust") == std::vector<std::size_t>{13});
    const auto quantile = leftOut("quantile");
    CHECK(std::find(quantile.begin(), quantile.end(), 13) != quantile.end());
}

TEST_CASE("TEC map: grid, back to the signals and IONEX", "[gnss][iono]")
{
    const Network   n;
    const TecMapper m(n.list(), {at(1.0), at(2.0)}, area(), GAP);
    const TecGrid   g = m.grid(1, TecMethod::KRIGING);
    REQUIRE(g.latDeg.size() == 13);
    REQUIRE(g.lonDeg.size() == 27);
    CHECK_THAT(g.at(50.0, 12.0), WithinAbs(m.at(1, 50.0, 12.0, TecMethod::KRIGING).vtecTecu, 1e-9));
    CHECK_THAT(g.at(50.4, 12.7), WithinAbs(m.at(1, 50.4, 12.7, TecMethod::KRIGING).vtecTecu, 0.15));
    CHECK(std::isnan(g.at(43.9, 12.0)));
    CHECK(std::isnan(g.at(50.0, 26.1)));

    IonexFile f;
    f.mappingFunction = "MSLM";
    f.mapHeight       = 450.0;
    for (std::size_t k = 0; k < 2; ++k) {
        const TecGrid grid = m.grid(k, TecMethod::KRIGING);
        TecMap        map;
        map.time = grid.time;
        map.lats.assign(grid.latDeg.rbegin(), grid.latDeg.rend());
        map.lons = grid.lonDeg;
        for (auto r = grid.values.rbegin(); r != grid.values.rend(); ++r) {
            auto& row = map.tec.emplace_back();
            for (const auto& v : *r) row.push_back(v.vtecTecu);
        }
        f.tecMaps.push_back(map);
    }
    f.tecMaps[1].tec[0][0] = std::nan("");
    const auto path = (std::filesystem::temp_directory_path() / "loki_test_map.inx").string();
    writeIonex(f, path, {"test"});
    const IonexFile back = readIonex(path);
    std::filesystem::remove(path);
    REQUIRE(back.tecMaps.size() == 2);
    CHECK(back.tecMaps[1].lats == f.tecMaps[1].lats);
    CHECK(back.tecMaps[1].lons == f.tecMaps[1].lons);
    CHECK_THAT(back.mapHeight, WithinAbs(450.0, 1e-9));
    CHECK(std::isnan(back.tecMaps[1].tec[0][0]));
    CHECK_THAT(back.tecMaps[1].tec[6][12], WithinAbs(f.tecMaps[1].tec[6][12], 0.051));
    CHECK_THAT(ionexVtec(back, at(2.0), 50.0, 12.0), WithinAbs(g.at(50.0, 12.0), 0.051));
}

TEST_CASE("TEC map: too little data", "[gnss][iono]")
{
    const Network n;
    auto          two = n.list();
    two.resize(2);
    CHECK_THROWS_AS(TecMapper(two, {at(2.0)}, area(), GAP), DataException);
    CHECK_THROWS_AS(TecMapper(n.list(), {at(5.0)}, area(), GAP), DataException);
    CHECK_THROWS_AS(tecMethodFromString("spline"), ConfigException);
}
