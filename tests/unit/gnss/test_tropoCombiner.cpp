#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <loki/core/exceptions.hpp>
#include <loki/gnss/tropoCombiner.hpp>

#include <cmath>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

using namespace loki;
using namespace loki::gnss;
using Catch::Matchers::WithinAbs;

namespace {

const std::filesystem::path INPUT = LOKI_SAMPLES_INPUT;
constexpr double            DAY_S = 86400.0;
const GpsTime               FIRST{2303, 5.0 * DAY_S}, LAST{2303, 6.0 * DAY_S};      // 1 March 2024

WeatherGrid sampleModel() { return WeatherGrid(INPUT / "gnss_combine_era5.grib", INPUT / "gnss_combine_terrain.grib"); }

std::vector<TropoStation> sampleStations() { return readTropoNetwork(INPUT / "gnss_combine.tro"); }

std::string bytesOf(const std::filesystem::path& file)
{
    std::ifstream in(file, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

/// Reads GRIB from a text of bytes.
std::vector<GribField> gribOf(const std::string& bytes)
{
    const auto file = std::filesystem::temp_directory_path() / "loki_test_combiner.grib";
    std::ofstream(file, std::ios::binary) << bytes;
    try {
        auto out = readGrib(file);
        std::filesystem::remove(file);
        return out;
    } catch (...) {
        std::filesystem::remove(file);
        throw;
    }
}

} // namespace

TEST_CASE("GRIB: fields of the sample", "[gribReader]")
{
    const auto fields = readGrib(INPUT / "gnss_combine_era5.grib");
    REQUIRE(fields.size() == 3 * 3 * 13);
    const auto& f = fields.front();
    CHECK(f.parameter == 129);
    CHECK_FALSE(f.surface);
    CHECK(f.levelHpa == 1000.0);
    CHECK(f.rows == 7);
    CHECK(f.columns == 9);
    CHECK(f.northDeg == 50.0);
    CHECK(f.westDeg == 13.0);
    CHECK_THAT(f.latStepDeg, WithinAbs(0.5, 1e-12));
    CHECK_THAT(f.lonStepDeg, WithinAbs(0.5, 1e-12));
    CHECK_THAT(f.time.totalSeconds() - FIRST.totalSeconds(), WithinAbs(18.0, 1e-3));       // 0 h UTC
    // Values read by the library eccodes of ECMWF.
    CHECK_THAT(f.at(0, 0), WithinAbs(842.05078125, 1e-6));
    CHECK_THAT(f.at(0, 1), WithinAbs(874.23046875, 1e-6));
    CHECK_THAT(f.at(6, 8), WithinAbs(1108.36328125, 1e-6));
    CHECK(readGrib(INPUT / "gnss_combine_terrain.grib").front().surface);
}

TEST_CASE("GRIB: a mask of missing values and a negative west", "[gribReader]")
{
    std::string g = bytesOf(INPUT / "gnss_combine_terrain.grib");
    REQUIRE(g.size() == 210);
    // Longitudes -4 to 0 instead of 13 to 17 deg, sign in the first bit: -4000 = 0x800fa0.
    const std::size_t grid = 8 + 28;
    g.replace(grid + 13, 3, std::string("\x80\x0f\xa0", 3));
    g.replace(grid + 20, 3, std::string("\x00\x00\x00", 3));
    CHECK(gribOf(g).front().westDeg == -4.0);
    CHECK_THAT(gribOf(g).front().lonStepDeg, WithinAbs(0.5, 1e-12));

    // The second point is missing: its value is not in the data, so the others move by one.
    const auto  plain = gribOf(g).front();
    std::string mask("\x00\x00\x0e\x00\x00\x00\xbf\xff\xff\xff\xff\xff\xff\xff", 14);
    std::string masked = g;
    masked[8 + 7] = static_cast<char>(0xC0);
    masked.insert(grid + 32, mask);
    masked[6] = static_cast<char>(masked.size());
    const auto f = gribOf(masked).front();
    CHECK(f.values[0] == plain.values[0]);
    CHECK(std::isnan(f.values[1]));
    CHECK(f.values[2] == plain.values[1]);
}

TEST_CASE("GRIB: damaged and other files", "[gribReader]")
{
    const std::string g = bytesOf(INPUT / "gnss_combine_terrain.grib");
    CHECK_THROWS_AS(gribOf("time;value"), ParseException);
    CHECK_THROWS_AS(gribOf(""), ParseException);
    CHECK_THROWS_AS(gribOf(g.substr(0, 150)), ParseException);
    std::string second = g;
    second[7] = 2;                                  // edition
    CHECK_THROWS_AS(gribOf(second), ParseException);
    std::string wrongLength = g;
    wrongLength[8 + 28 + 1] = 1;                    // the grid section is longer than the message
    CHECK_THROWS_AS(gribOf(wrongLength), ParseException);
    std::string spherical = g;
    spherical[8 + 28 + 5] = 50;
    CHECK_THROWS_AS(gribOf(spherical), ParseException);
    CHECK_THROWS_AS(readGrib("nothing.grib"), IoException);
}

TEST_CASE("WeatherGrid: profile between the points and terrain", "[weatherGrid]")
{
    const WeatherGrid m = sampleModel();
    REQUIRE(m.times().size() == 3);
    CHECK(m.covers(47.0, 17.0));
    CHECK_FALSE(m.covers(46.9, 15.0));
    const auto middle = m.profile(1, 49.75, 13.25), a = m.profile(1, 50.0, 13.0), b = m.profile(1, 50.0, 13.5),
               c = m.profile(1, 49.5, 13.0), d = m.profile(1, 49.5, 13.5);
    REQUIRE(middle.levels.size() == 13);
    CHECK(middle.levels.front().pressureHpa == 1000.0);
    for (std::size_t i = 0; i < 13; ++i)
        CHECK_THAT(middle.levels[i].heightM, WithinAbs(0.25 * (a.levels[i].heightM + b.levels[i].heightM + c.levels[i].heightM
                                                               + d.levels[i].heightM), 1e-6));
    // The sample has 1012 hPa + 0.8 hPa for a degree east of 15 deg - 0.1 hPa for an hour at the sea level.
    CHECK_THAT(weatherPressure(m.profile(0, 48.0, 15.0), 48.0 * 3.14159265 / 180.0, 0.0), WithinAbs(1012.0, 0.01));
    CHECK_THAT(weatherPressure(m.profile(1, 48.0, 16.0), 48.0 * 3.14159265 / 180.0, 0.0), WithinAbs(1012.2, 0.01));
    REQUIRE(m.terrainM(50.0, 14.0));
    CHECK_THAT(*m.terrainM(50.0, 14.0), WithinAbs(500.0, 0.01));
    CHECK_FALSE(WeatherGrid(INPUT / "gnss_combine_era5.grib").terrainM(50.0, 14.0));
    CHECK_THROWS_AS(WeatherGrid(INPUT / "gnss_combine_terrain.grib"), DataException);
}

TEST_CASE("Network: all stations of a troposphere file", "[troposphereFile]")
{
    const auto list = sampleStations();
    REQUIRE(list.size() == 16);
    CHECK(list.front().name == "ST0100XXX");
    CHECK(list.front().epochs.size() == 12);
    CHECK_THAT(list.front().heightM - list.front().seaLevelM, WithinAbs(45.0, 1e-6));
    CHECK(list.front().epochs.front().ztdM > 2.0);
    // The file without positions of stations.
    CHECK_THROWS_AS(readTropoNetwork(INPUT / "gnss_tropo.tro"), ParseException);
}

TEST_CASE("TropoCombiner: wet delay of the stations between them and at another height", "[tropoCombiner]")
{
    const WeatherGrid m = sampleModel();
    auto              stations = sampleStations();
    const auto        changed  = correctSeaLevels(stations, Gpt3::fromGrids());
    REQUIRE(changed.size() == 1);
    CHECK(changed.front() == "LOW100XXX");
    const TropoCombiner c(stations, m, FIRST, LAST);
    REQUIRE(c.times().size() == 12);
    REQUIRE(c.stations().size() == 16);
    for (const auto& s : c.stations()) CHECK(s.used == (s.name != "BAD100XXX"));

    // More wet delay than in the model: 10 mm + 2 mm for a degree east of 15 deg, times (p / p0)^4 at a height.
    for (const double lon : {14.5, 16.0})
        for (const double height : {200.0, 1500.0}) {
            const auto   place = c.weather(48.3, lon, height);
            const auto   d     = c.at(place, 5, CombineVariant::DIFFERENCE);
            const double toPlace = 1.0 / place.at(c.times()[5]).seaFactor;
            CHECK_THAT(d.zwdM - d.zwdModelM, WithinAbs((0.010 + 0.002 * (lon - 15.0)) * toPlace, 0.001));
            CHECK_THAT(d.ztdM(), WithinAbs(d.zhdM + d.zwdM, 1e-12));
            const auto a = c.at(place, 5, CombineVariant::GNSS);
            CHECK_THAT(a.zwdM, WithinAbs(d.zwdM, 0.003));
            // Weighted variants are between GNSS and the model, E is the model.
            const auto b = c.at(place, 5, CombineVariant::GNSS_MORE), e = c.at(place, 5, CombineVariant::EQUAL);
            CHECK_THAT(b.zwdM, WithinAbs(0.8 * a.zwdM + 0.2 * d.zwdModelM, 1e-9));
            CHECK_THAT(e.zwdM, WithinAbs(0.5 * (a.zwdM + d.zwdModelM), 1e-9));
            CHECK(c.at(place, 5, CombineVariant::MODEL).zwdM == d.zwdModelM);
            CHECK(a.iwvKgM2 > 100.0 * a.zwdM);
        }
    // The wet delay falls to about a half in 1500 m.
    CHECK_THAT(c.weather(48.3, 15.0, 1500.0).at(c.times()[0]).seaFactor, WithinAbs(2.05, 0.15));
}

TEST_CASE("TropoCombiner: errors at places that were left out", "[tropoCombiner]")
{
    const WeatherGrid m = sampleModel();
    auto              stations = sampleStations();
    correctSeaLevels(stations, Gpt3::fromGrids());
    // A twin 100 m from the first station: both are one place and must not help each other.
    TropoStation twin = stations.front();
    twin.name = "TWIN00XXX";
    twin.latDeg += 0.001;
    stations.push_back(twin);
    const TropoCombiner c(stations, m, FIRST, LAST);
    CHECK(c.stations().front().place == c.stations().back().place);
    const auto alone = c.withoutStations(0, {CombineVariant::GNSS, CombineVariant::MODEL});
    REQUIRE(alone.size() == 2);
    // Without the twin the error is millimetres, with it only the noise of 1 mm would be left.
    std::vector<TropoStation> others(stations.begin() + 1, stations.end() - 1);
    const TropoCombiner       without(others, m, FIRST, LAST);
    const auto expected = without.at(without.weather(twin.latDeg, twin.lonDeg, twin.seaLevelM), 3, CombineVariant::GNSS);
    CHECK_THAT(alone[0].back()[3], WithinAbs(expected.ztdM(), 0.002));

    for (const int groups : {0, 3, 2})
        for (const auto& k : c.check(groups)) {
            CHECK(k.count == 16 * 12);
            CHECK_THAT(k.rmsM * k.rmsM, WithinAbs(k.stdM * k.stdM + k.meanM * k.meanM, 1e-12));
            if (k.variant == CombineVariant::DIFFERENCE) CHECK(k.rmsM < 0.0025);
            if (k.variant == CombineVariant::GNSS) CHECK(k.rmsM < 0.0045);
            if (k.variant == CombineVariant::MODEL) CHECK_THAT(k.meanM, WithinAbs(-0.0075, 0.001));
        }
}

TEST_CASE("TropoCombiner: wrong input", "[tropoCombiner]")
{
    const WeatherGrid m = sampleModel();
    auto              stations = sampleStations();
    CHECK_THROWS_AS(TropoCombiner(stations, m, {2304, 0.0}, {2304, DAY_S}), DataException);
    const TropoCombiner c(stations, m, FIRST, LAST);
    CHECK_THROWS_AS(c.weather(46.0, 15.0, 300.0), DataException);
    stations.resize(4);
    CHECK_THROWS_AS(TropoCombiner(stations, m, FIRST, LAST), DataException);
    CHECK(combineVariantFromString("c") == CombineVariant::KRIGING);
    CHECK_THROWS_AS(combineVariantFromString("G"), ConfigException);
    CHECK_THROWS_AS(combineVariantFromString(""), ConfigException);
}
