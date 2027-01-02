#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <loki/core/exceptions.hpp>
#include <loki/gnss/cdsClient.hpp>
#include <loki/gnss/weatherProfile.hpp>
#include <loki/gnss/zipReader.hpp>

#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <numbers>
#include <string>
#include <utility>

using namespace loki;
using namespace loki::gnss;
using Catch::Matchers::ContainsSubstring;
using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinRel;

namespace {

/// Text file that is deleted at the end of a test.
class TempFile {
public:
    TempFile(const std::string& name, const std::string& text)
        : path(std::filesystem::temp_directory_path() / ("loki_weather_" + name))
    {
        std::ofstream(path, std::ios::binary) << text;
    }
    ~TempFile() { std::error_code ec; std::filesystem::remove(path, ec); }
    TempFile(const TempFile&) = delete;
    TempFile& operator=(const TempFile&) = delete;
    const std::filesystem::path path;
};

constexpr double G0 = 9.80665, GAS = 287.058, LAPSE = 0.0065, WARM = 285.0, GROUND_HPA = 1000.0, DECAY = 2.5;
constexpr double VAPOUR_HPA = 10.0;
constexpr double LAT = 50.0 * std::numbers::pi / 180.0;

/// Weather with a constant lapse rate and e / e0 = (P / P0)^(DECAY + 1), zero height at 1000 hPa.
WeatherEpoch analytic()
{
    WeatherEpoch e;
    for (const double p : {1000.0, 925.0, 850.0, 700.0, 600.0, 500.0, 400.0, 300.0, 250.0}) {
        const double ratio = p / GROUND_HPA;
        const double t = WARM * std::pow(ratio, GAS * LAPSE / G0), v = VAPOUR_HPA * std::pow(ratio, DECAY + 1.0);
        WeatherLevel l;
        l.pressureHpa      = p;
        l.heightM          = (WARM - t) / LAPSE;
        l.temperatureK     = t;
        l.specificHumidity = 0.621981 * v / (p - 0.378019 * v);
        e.levels.push_back(l);
    }
    return e;
}

const std::string HEAD = "valid_time,pressureLevel,z,q,t,latitude,longitude\n";

} // namespace

TEST_CASE("Weather profile: pressure, humidity and delay of an analytic atmosphere", "[gnss][weather]")
{
    // Integral of the wet refractivity by small steps, independent of the library.
    const auto wetAndVapour = [](double h0) {
        double sum = 0.0, water = 0.0;
        for (double h = h0 + 0.5; h < 11000.0; h += 1.0) {
            const double t = WARM - LAPSE * h;
            const double v = VAPOUR_HPA * std::pow(t / WARM, G0 / (GAS * LAPSE) * (DECAY + 1.0));
            sum += 1.0e-6 * (22.1 * v / t + 3.776e5 * v / (t * t));
            water += 100.0 * v / (461.522 * t);
        }
        return std::pair{sum, water};
    };
    for (const double h : {0.0, 800.0, 2500.0}) {
        const auto c = weatherColumn(analytic(), LAT, h, 0.0);
        const double t = WARM - LAPSE * h;
        CHECK_THAT(c.pressureHpa, WithinAbs(GROUND_HPA * std::pow(t / WARM, G0 / (GAS * LAPSE)), 0.3));
        CHECK_THAT(c.temperatureK, WithinAbs(t, 0.05));
        const auto [wet, water] = wetAndVapour(h);
        CHECK_THAT(c.zwdM, WithinRel(wet, 0.02));
        CHECK_THAT(c.iwvKgM2, WithinRel(water, 0.02));
        CHECK_THAT(c.decay.lambda, WithinAbs(DECAY, 0.1));
        // The model of 2014 was made for 10 mm.
        CHECK_THAT(c.zwdModelM, WithinAbs(c.zwdM, 0.01));
    }
    // A point on the geoid is higher by the undulation over the ellipsoid.
    CHECK_THAT(weatherColumn(analytic(), LAT, 845.0, 45.0).pressureHpa,
               WithinAbs(weatherColumn(analytic(), LAT, 800.0, 0.0).pressureHpa, 1.0e-9));
}

TEST_CASE("Weather profile: geopotential height", "[gnss][weather]")
{
    CHECK_THAT(geopotentialHeight(LAT, 0.0), WithinAbs(0.0, 1.0e-9));
    // At 45 deg normal gravity is 9.80620 and the radius about 6356.8 km.
    CHECK_THAT(geopotentialHeight(std::numbers::pi / 4.0, 5000.0), WithinAbs(4995.84, 0.05));
    CHECK(geopotentialHeight(0.0, 5000.0) < geopotentialHeight(std::numbers::pi / 2.0, 5000.0));
}

TEST_CASE("Weather profile: wet delay follows pressure with its own decay", "[gnss][weather]")
{
    CHECK_THAT(zwdAtPressure(0.1, 1000.0, 1000.0, 3.0), WithinAbs(0.1, 1.0e-12));
    CHECK_THAT(zwdAtPressure(0.1, 1000.0, 500.0, 3.0), WithinAbs(0.1 / 16.0, 1.0e-12));
}

TEST_CASE("Weather profile: reads the file of the Climate Data Store", "[gnss][weather]")
{
    const TempFile f("cds.csv", HEAD
        + "2024-03-01 06:00:00,850.0,13000,0.003,279,50.0,14.75\n2024-03-01 00:00:00,850.0,13100,0.003,279,50.0,14.75\n"
          "2024-03-01 00:00:00,1000.0,400,0.005,285,50.0,14.75\n2024-03-01 06:00:00,1000.0,300,0.005,284,50.0,14.75\n"
          "2024-03-01 06:00:00,700.0,28000,0.001,268,50.0,14.75\n2024-03-01 00:00:00,700.0,28100,0.001,268,50.0,14.75\n");
    const WeatherProfile p(f.path);
    REQUIRE(p.epochs().size() == 2);
    REQUIRE(p.epochs().front().levels.size() == 3);
    CHECK(p.epochs().front().levels.front().pressureHpa == 1000.0);     // from the ground up
    CHECK_THAT(p.epochs().front().levels.front().heightM, WithinAbs(400.0 / G0, 1.0e-9));
    CHECK_THAT(p.epochs()[1].time.sow - p.epochs()[0].time.sow, WithinAbs(21600.0, 1.0e-6));

    const TempFile columns("columns.csv", "valid_time,z,q,t\n2024-03-01 00:00:00,1,0.1,280\n");
    CHECK_THROWS_AS(WeatherProfile(columns.path), ParseException);
    const TempFile celsius("celsius.csv", HEAD + "2024-03-01 00:00:00,1000.0,400,0.005,12,50.0,14.75\n");
    CHECK_THROWS_AS(WeatherProfile(celsius.path), DataException);
    const TempFile empty("empty.csv", HEAD);
    CHECK_THROWS_AS(WeatherProfile(empty.path), LOKIException);
}

TEST_CASE("ZIP archive: stored and packed files, damaged archives", "[gnss][weather]")
{
    // Made by Python zipfile: a.csv stored "x,y\n1,2\n", d/b.csv packed 40 times "0123456789".
    std::string zip;
    const std::string hex = 
        "504b03041400000000000000210023df7200080000000800000005000000612e637376782c790a312c320a504b030414"
        "000000080000002100b4eca07a110000009001000007000000642f622e6373763330343236313533b7b03418650d0216"
        "00504b010214031400000000000000210023df7200080000000800000005000000000000000000000080010000000061"
        "2e637376504b0102140314000000080000002100b4eca07a110000009001000007000000000000000000000080012b00"
        "0000642f622e637376504b0506000000000200020068000000610000000000";
    for (std::size_t i = 0; i < hex.size(); i += 2) zip += static_cast<char>(std::stoi(hex.substr(i, 2), nullptr, 16));
    const auto files = readZip(zip);
    REQUIRE(files.size() == 2);
    CHECK(files[0].first == "a.csv");
    CHECK(files[0].second == "x,y\n1,2\n");
    CHECK(files[1].second.size() == 400);
    CHECK(files[1].second.substr(390) == "0123456789");

    CHECK_THROWS_AS(readZip("not an archive"), ParseException);
    // No cut and no changed byte may read outside of the archive.
    for (std::size_t n = 0; n < zip.size(); ++n) {
        CHECK_THROWS_AS(readZip(zip.substr(0, n)), ParseException);
        std::string bad = zip;
        bad[n] = static_cast<char>(bad[n] ^ 0xff);
        try { (void)readZip(bad); } catch (const ParseException&) {}
    }
}

TEST_CASE("Climate Data Store: key file and request", "[gnss][weather]")
{
    const TempFile good("rc_good", "url: https://cds.climate.copernicus.eu/api/\r\nkey: 1234-abcd\r\n");
    const auto     a = readCdsAccess(good.path);
    CHECK(a.url == "https://cds.climate.copernicus.eu/api");
    CHECK(a.key == "1234-abcd");
    const TempFile noKey("rc_nokey", "url: https://cds.climate.copernicus.eu/api\n");
    CHECK_THROWS_AS(readCdsAccess(noKey.path), ParseException);
    // The key must not travel without encryption.
    const TempFile open("rc_open", "url: http://cds.climate.copernicus.eu/api\nkey: 1234-abcd\n");
    CHECK_THROWS_AS(readCdsAccess(open.path), ParseException);

    Era5Request r{49.9137, 14.7856, ProductDate::fromYearDoy(2024, 75), ProductDate::fromYearDoy(2024, 76)};
    CHECK(r.fileName() == "ERA5_N5000E01475_20240315_20240316.csv");
    CHECK_THAT(r.body(), ContainsSubstring("\"date\":[\"2024-03-15/2024-03-16\"]"));
    CHECK_THAT(r.body(), ContainsSubstring("\"location\":{\"latitude\":50.0,\"longitude\":14.75}"));
    r.latDeg = -33.1;
    r.lonDeg = -0.3;
    CHECK(r.fileName() == "ERA5_S3300W00025_20240315_20240316.csv");

    // The borders of an area go outwards to the grid.
    const Era5AreaRequest area{51.1, -0.1, 47.0, 22.9, ProductDate::fromYearDoy(2024, 75), ProductDate::fromYearDoy(2024, 76)};
    CHECK(area.levelsFileName() == "ERA5_N5125W00025_N4700E02300_20240315_20240316.grib");
    CHECK(area.terrainFileName() == "ERA5_N5125W00025_N4700E02300_terrain.grib");
    CHECK(area.levels().dataset == "reanalysis-era5-pressure-levels");
    CHECK_THAT(area.levels().body, ContainsSubstring("\"area\":[51.25,-0.25,47.0,23.0]"));
    CHECK_THAT(area.levels().body, ContainsSubstring("\"data_format\":\"grib\""));
    CHECK(area.terrain().dataset == "reanalysis-era5-single-levels");
}

// Hidden: runs under cds_server.py, which plays the Climate Data Store.
TEST_CASE("Climate Data Store: download from a pretended server", "[.cds]")
{
    const char* expected = std::getenv("LOKI_CDS_EXPECTED");
    REQUIRE(expected != nullptr);
    const auto   dest = std::filesystem::temp_directory_path() / "loki_weather_download" / "era5.csv";
    std::filesystem::remove_all(dest.parent_path());
    const Era5Request r{49.9, 14.8, ProductDate::fromYearDoy(2024, 75), ProductDate::fromYearDoy(2024, 76)};
    std::string       message;
    try {
        CdsClient(findCdsAccess()).download(r.request(), dest);
    } catch (const IoException& e) {
        message = e.what();
    }
    if (std::string(expected) == "ok") {
        CHECK(message.empty());
        CHECK(WeatherProfile(dest).epochs().size() == 1);
    } else {
        CHECK_THAT(message, ContainsSubstring(expected));
        CHECK_FALSE(std::filesystem::exists(dest));
    }
    CHECK_THAT(message, !ContainsSubstring("secret-key"));
    std::filesystem::remove_all(dest.parent_path());
}
