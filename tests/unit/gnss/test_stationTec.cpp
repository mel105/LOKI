#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <loki/core/exceptions.hpp>
#include <loki/gnss/gnssProductCatalog.hpp>
#include <loki/gnss/gnssUtils.hpp>
#include <loki/gnss/ionexFile.hpp>
#include <loki/gnss/ionoConfigLoader.hpp>
#include <loki/gnss/rinexNavParser.hpp>
#include <loki/gnss/rinexObsParser.hpp>
#include <loki/gnss/stationTec.hpp>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <numbers>

using namespace loki;
using namespace loki::gnss;
using Catch::Matchers::WithinAbs;

namespace {

const std::string INPUT = LOKI_SAMPLES_INPUT;

/// The ionosphere of the sample data, see gnss_ionosphere() in make_samples.py.
double truth(double lat, double lon, double hour)
{
    return 22.0 + 12.0 * std::cos(2.0 * std::numbers::pi * (hour + lon / 15.0 - 14.0) / 24.0) - 0.15 * (lat - 48.0);
}

GpsTime at(double hour) { return shiftTime(gpsTimeFromCalendar(2024, 3, 1, 0, 0, 0.0), 3600.0 * hour); }

double hourOf(const GpsTime& t) { return (t.totalSeconds() - at(0.0).totalSeconds()) / 3600.0; }

struct Sample {
    ObsFile obs = RinexObsParser{}.parse(INPUT + "gnss_iono.rnx");
    NavFile nav = RinexNavParser{}.parse(INPUT + "gnss_iono_nav.rnx");
    OsbFile osb = ObsBiasParser{}.parse(INPUT + "gnss_iono.bia");
};

const Sample& sample()
{
    static const Sample s;
    return s;
}

} // namespace

TEST_CASE("IONEX: maps, grid and biases of receivers", "[gnss][iono]")
{
    const IonexFile f = readIonex(INPUT + "gnss_iono.inx");
    REQUIRE(f.tecMaps.size() == 7);
    CHECK(f.tecMaps[0].lats.size() == 36);
    CHECK(f.tecMaps[0].lons.size() == 37);
    CHECK_THAT(f.mapHeight, WithinAbs(450.0, 1e-9));
    CHECK_THAT(f.stationBiasNs.at("GDEMO"), WithinAbs(5.0, 1e-9));
    CHECK_THAT(f.stationBiasNs.at("EDEMO"), WithinAbs(-3.0, 1e-9));
    // At a point of the grid the value is the written one, rounded to 0.1.
    CHECK_THAT(ionexVtec(f, at(9.0), 47.5, 20.0), WithinAbs(truth(47.5, 20.0, 9.0), 0.051));
    // Between the maps they turn with the Sun; without this the error would be up to 1 TECU.
    for (const double lon : {-179.0, -60.0, 3.3, 178.0})
        CHECK_THAT(ionexVtec(f, at(10.4), 43.3, lon), WithinAbs(truth(43.3, lon, 10.4), 0.12));
    CHECK_THAT(ionexVtec(f, at(10.4), 89.0, 10.0), WithinAbs(truth(87.5, 10.0, 10.4), 0.12));
    CHECK(std::isnan(ionexVtec(f, at(7.9), 45.0, 10.0)));
    CHECK(std::isnan(ionexVtec(f, at(14.1), 45.0, 10.0)));
}

TEST_CASE("IONEX: missing values, following day and damaged files", "[gnss][iono]")
{
    std::ifstream in(INPUT + "gnss_iono.inx");
    std::string   text((std::istreambuf_iterator<char>(in)), {});
    const auto    path = std::filesystem::temp_directory_path() / "loki_test_iono.inx";
    const auto    save = [&path](const std::string& t) { std::ofstream(path) << t; return path.string(); };
    const std::string end = "LAT/LON1/LON2/DLON/H\n";

    std::string missing = text;
    missing.replace(missing.find(end) + end.size(), 5, " 9999");
    const IonexFile f = readIonex(save(missing));
    CHECK(std::isnan(f.tecMaps[0].tec[0][0]));
    CHECK(std::isnan(ionexVtec(f, at(8.0), 86.0, -179.0)));
    CHECK(std::isfinite(ionexVtec(f, at(8.0), 86.0, 0.0)));

    IonexFile joined = f;
    IonexFile next   = f;
    for (auto& m : next.tecMaps) m.time = shiftTime(m.time, 6 * 3600.0);
    appendIonex(joined, next);
    CHECK(joined.tecMaps.size() == 13);         // 14:00 is in both
    next.mapHeight = 400.0;
    CHECK_THROWS_AS(appendIonex(joined, next), DataException);

    CHECK_THROWS_AS(readIonex(save(text.substr(0, text.size() / 2))), ParseException);
    CHECK_THROWS_AS(readIonex(INPUT + "gnss_iono.rnx"), ParseException);
    CHECK_THROWS_AS(readIonex(INPUT + "no_such_file.inx"), FileNotFoundException);
    std::filesystem::remove(path);
}

TEST_CASE("Geometry of the thin layer", "[gnss][iono]")
{
    const auto over = piercePoint(50.0, 14.0, 90.0, 123.0, 450.0);
    CHECK_THAT(over.latDeg, WithinAbs(50.0, 1e-9));
    CHECK_THAT(over.lonDeg, WithinAbs(14.0, 1e-9));
    // 30 deg over the horizon: 60 - asin(cos 30 * 6371 / 6821) = 6.0123 deg along the meridian.
    CHECK_THAT(piercePoint(50.0, 14.0, 30.0, 180.0, 450.0).latDeg, WithinAbs(50.0 - 6.0123, 1e-3));
    CHECK(piercePoint(0.0, 179.0, 20.0, 90.0, 450.0).lonDeg < -170.0);

    CHECK_THAT(ionoMapping(90.0, 450.0, false), WithinAbs(1.0, 1e-12));
    CHECK_THAT(ionoMapping(30.0, 450.0, false), WithinAbs(1.0 / std::cos(std::asin(6371.0 / 6821.0 * std::cos(std::numbers::pi / 6))), 1e-12));
    CHECK(ionoMapping(10.0, 450.0, true) < ionoMapping(10.0, 450.0, false));
    CHECK_THAT(metresPerTecu(1575.42e6, 1227.60e6), WithinAbs(0.1050, 2e-4));      // the known 9.52 TECU for 1 m
}

TEST_CASE("TEC of a station under a known ionosphere", "[gnss][iono]")
{
    const Sample&          s = sample();
    const StationTecResult r = StationTec(IonoConfig{}, {"GPS", "GALILEO"}, 15.0).compute(s.obs, s.nav, s.osb);

    REQUIRE(r.biases.size() == 2);
    CHECK(r.biases[0].code2 == "C2W");
    CHECK_THAT(r.biases[0].ns, WithinAbs(5.0, 0.3));
    CHECK(r.biases[1].code2 == "C5Q");
    CHECK_THAT(r.biases[1].ns, WithinAbs(-3.0, 0.3));

    REQUIRE(r.zenith.size() >= 12);
    for (const auto& z : r.zenith) {
        CHECK_THAT(z.vtecTecu, WithinAbs(truth(r.geocentricLatDeg, r.lonDeg, hourOf(z.time)), 0.5));
        CHECK_THAT(z.northTecu, WithinAbs(-0.15, 0.1));
    }
    double worst = 0.0;
    for (const auto& a : r.arcs)
        for (const auto& p : a.samples) {
            if (a.satellite == "E12") continue;
            worst = std::max(worst, std::abs(p.vtecTecu - truth(p.pierce.latDeg, p.pierce.lonDeg, hourOf(p.time))));
        }
    CHECK(worst < 1.0);

    SECTION("a slip on the second frequency starts a new part")
    {
        const auto before = std::find_if(r.arcs.begin(), r.arcs.end(), [](const TecArc& a) {
            return a.satellite == "G17" && hourOf(a.end) > 10.9 && hourOf(a.end) < 11.0;
        });
        CHECK(before != r.arcs.end());
    }
    SECTION("waves of TEC are disturbances")
    {
        double calm = 0.0, wave = 0.0;
        for (const auto& a : r.arcs)
            for (const auto& p : a.samples) {
                if (!std::isfinite(p.roti)) continue;
                const double h = hourOf(p.time);
                if (a.satellite == "E12" && h > 10.05 && h < 10.45) wave = std::max(wave, p.roti);
                else if (a.satellite != "E12") calm = std::max(calm, p.roti);
            }
        CHECK(calm < 0.1);
        CHECK(wave > 1.0);
        CHECK(r.nFastChanges > 10);
        CHECK(r.nInterruptions == 1);
    }
}

TEST_CASE("TEC with a given bias of the receiver and unknown satellites", "[gnss][iono]")
{
    const Sample& s   = sample();
    OsbFile       osb = s.osb;
    std::erase_if(osb.records, [](const auto& e) { return std::get<0>(e.first) == GnssSystem::GALILEO; });
    const StationTec engine(IonoConfig{}, {"GPS", "GALILEO"}, 15.0);
    const auto       r = engine.compute(s.obs, s.nav, osb, {{GnssSystem::GPS, 6.0}});
    REQUIRE(r.biases.size() == 1);
    CHECK(r.biases[0].given);
    CHECK_THAT(r.biases[0].ns, WithinAbs(6.0, 1e-12));
    CHECK_FALSE(r.withoutBias.empty());
    CHECK(r.withoutBias.front().front() == 'E');
    // 1 ns too much is 2.85 TECU along the signal, a bit less vertically.
    const auto& z = r.zenith[r.zenith.size() / 2];
    CHECK_THAT(z.vtecTecu - truth(r.geocentricLatDeg, r.lonDeg, hourOf(z.time)), WithinAbs(2.2, 0.8));

    osb.records.clear();
    CHECK_THROWS_AS(engine.compute(s.obs, s.nav, osb), DataException);
    CHECK_THROWS_AS(StationTec(IonoConfig{}, {}, 15.0).compute(s.obs, s.nav, s.osb), DataException);
}

TEST_CASE("Configuration of loki_iono and the file of maps", "[gnss][iono]")
{
    const auto c = IonoConfigLoader::parse({{"receiver_bias", "maps"}, {"ionex_files", {"a.inx", "b.inx"}}}, "/w");
    CHECK(c.receiverBias == "maps");
    CHECK(c.ionexFiles.size() == 2);
    CHECK_THROWS_AS(IonoConfigLoader::parse({{"mapping", "cos"}}, "/w"), ConfigException);
    CHECK_THROWS_AS(IonoConfigLoader::parse({{"receiver_bias", "none"}}, "/w"), ConfigException);
    CHECK_THROWS_AS(IonoConfigLoader::parse({{"node_min", 1}}, "/w"), ConfigException);
    CHECK(c.task == "station");
    const auto map = [](const nlohmann::json& j) { return IonoConfigLoader::parse({{"task", "map"}, {"map", j}}, "/w"); };
    CHECK(map({{"stations", {"GOPE00CZE"}}, {"method", "tps"}}).map.method == "tps");
    CHECK_THROWS_AS(IonoConfigLoader::parse({{"task", "maps"}}, "/w"), ConfigException);
    CHECK_THROWS_AS(map({{"method", "nearest"}}), ConfigException);
    CHECK_THROWS_AS(map({{"filter", "all"}}), ConfigException);
    CHECK_THROWS_AS(map({{"south_deg", 50}, {"north_deg", 40}}), ConfigException);
    CHECK_THROWS_AS(map({{"lat_step_deg", 0}}), ConfigException);
    CHECK_THROWS_AS(map({{"idw_points", 0}}), ConfigException);
    CHECK_THROWS_AS(map({{"step_min", 0}}), ConfigException);

    const GnssProductCatalog catalog("/d", "GOPE", "GOPE00CZE", ProductDate::fromYearDoy(2024, 75), {"COD0MGXFIN"});
    const auto               r = catalog.requests(productFromName("ion"));
    REQUIRE(r.size() == 1);
    CHECK(r[0].candidates.front().url
          == "https://www.aiub.unibe.ch/download/CODE/2024/COD0OPSFIN_20240750000_01D_01H_GIM.INX.gz");
}
