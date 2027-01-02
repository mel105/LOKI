#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <loki/core/exceptions.hpp>
#include <loki/gnss/tropoAnalyzer.hpp>
#include <loki/gnss/tropoConfigLoader.hpp>
#include <loki/gnss/troposphere.hpp>

#include <cmath>
#include <filesystem>
#include <fstream>
#include <numbers>
#include <string>

using namespace loki;
using namespace loki::gnss;
using Catch::Matchers::WithinAbs;

namespace {

/// Text file that is deleted at the end of a test.
class TempFile {
public:
    TempFile(const std::string& name, const std::string& text)
        : path(std::filesystem::temp_directory_path() / ("loki_test_" + name))
    {
        std::ofstream(path) << text;
    }
    ~TempFile() { std::error_code ec; std::filesystem::remove(path, ec); }
    TempFile(const TempFile&) = delete;
    TempFile& operator=(const TempFile&) = delete;
    const std::filesystem::path path;
};

} // namespace

TEST_CASE("GPT3: agrees with the original program of TU Wien", "[gnss][tropo]")
{
    // Results of gpt3_5.m published in the tests of Orekit.
    std::optional<Gpt3> model;
    try {
        model = Gpt3::fromGrids();
    } catch (const FileNotFoundException&) {
        SKIP("the grid was not downloaded");
    }
    constexpr double RAD = std::numbers::pi / 180.0;
    const auto       check = [&](double lat, double lon, double h, double doy, const Gpt3Values& expected) {
        const Gpt3Values v = model->at(lat * RAD, lon * RAD, h, doy);
        CHECK_THAT(v.pressureHpa, WithinAbs(expected.pressureHpa, 1.0e-6));
        CHECK_THAT(v.temperatureK, WithinAbs(expected.temperatureK, 1.0e-6));
        CHECK_THAT(v.vapourHpa, WithinAbs(expected.vapourHpa, 1.0e-6));
        CHECK_THAT(v.meanTempK, WithinAbs(expected.meanTempK, 1.0e-6));
    };
    check(48.20, 16.37, 156.0, 215.0, {1002.577297099, 273.15 + 22.060239452, 16.676583415, 281.064766962});
    check(77.5, 137.5, 0.0, 92.0, {1019.900868185, 273.15 - 18.589601195, 1.251369020, 250.211896532});
    check(80.0, 120.0, 100.0, 92.0, {1005.387362480, 273.15 - 19.730175236, 1.034448353, 249.451317840});

    // Across the meridian of 0 degrees and at a pole nothing jumps.
    CHECK_THAT(model->at(0.8, -1.0e-9, 0.0, 10.0).pressureHpa,
               WithinAbs(model->at(0.8, 1.0e-9, 0.0, 10.0).pressureHpa, 1.0e-5));
    CHECK(model->at(std::numbers::pi / 2.0, 1.0, 0.0, 10.0).pressureHpa > 950.0);
}

TEST_CASE("Gpt3: another file is refused", "[gnss][tropo]")
{
    const TempFile file("grid.grd", "% header\n 87.5 2.5 1 2 3\n");
    CHECK_THROWS_AS(Gpt3(file.path), ParseException);
}

TEST_CASE("TropoReference: reads both versions of SINEX_TRO", "[gnss][tropo]")
{
    const TempFile file("EUR.TRO",
        "%=TRO 2.00 ASI 2024:123:39812 EUR 2024:070:01800 2024:076:84600 P MIX\n+TROP/DESCRIPTION\n"
        " TROPO PARAMETERS NAMES        TROTOT STDDEV IWV STDDEV WMTEMP #ACTAK #ACDEL\n-TROP/DESCRIPTION\n"
        "+TROP/SOLUTION\n*STATION__ _EPOCH________  TROTOT    STDDEV\n"
        " GOPE00CZE 2024:075:01800  2256.9     6.2      14.372    3.016  268.500    6  0\n"
        " WTZR00DEU 2024:075:01800  2200.0     6.2      10.000    3.016  268.500    6  0\n"
        " GOPE00CZE 2024:075:05400  2255.3     5.0      14.189    2.929  268.600    6  0\n"
        " GOPE00CZE 2024:075:30600  2244.6     4.9      12.829    2.664  269.400    6  0\n-TROP/SOLUTION\n");
    const TropoReference r = readTropoReference(file.path, {"", "gope"});
    REQUIRE(r.station == "GOPE00CZE");
    REQUIRE(r.epochs.size() == 3);
    CHECK(r.epochs[0].time.week == 2305);
    CHECK_THAT(r.epochs[0].time.sow, WithinAbs(5 * 86400.0 + 1800.0, 1.0e-6));
    CHECK_THAT(r.epochs[0].ztdM, WithinAbs(2.2569, 1.0e-9));
    CHECK_THAT(r.epochs[0].iwvKgM2, WithinAbs(14.372, 1.0e-9));
    CHECK_THAT(r.epochs[0].meanTempK, WithinAbs(268.5, 1.0e-9));
    CHECK(std::isnan(r.epochs[0].gradientNorthM));

    const double day = 5 * 86400.0;
    CHECK_THAT(r.at({2305, day + 3600.0}, 7200.0).ztdM, WithinAbs(2.2561, 1.0e-9));
    CHECK_THAT(r.at({2305, day + 5400.0}, 7200.0).ztdM, WithinAbs(2.2553, 1.0e-9));
    CHECK(std::isnan(r.at({2305, day + 9000.0}, 7200.0).ztdM));       // in a gap
    CHECK(std::isnan(r.at({2305, day}, 7200.0).ztdM));                // before the start
    CHECK(readTropoReference(file.path, {"ZIMM00CHE"}).epochs.empty());

    const TempFile old("igs.zpd", "%=TRO 1.00 IGS\n+TROP/DESCRIPTION\n"
        " TROPO PARAMETER NAMES         TROTOT STDDEV TGNTOT STDDEV TGETOT STDDEV\n-TROP/DESCRIPTION\n"
        "+TROP/SOLUTION\n GOPE 24:075:01800 2256.9 1.0 -0.300 0.1 0.250 0.1\n-TROP/SOLUTION\n");
    const TropoReference o = readTropoReference(old.path, {"GOPE"});
    REQUIRE(o.epochs.size() == 1);
    CHECK(o.epochs[0].time.week == 2305);
    CHECK_THAT(o.epochs[0].gradientNorthM, WithinAbs(-0.0003, 1.0e-12));
    CHECK_THAT(o.epochs[0].gradientEastM, WithinAbs(0.00025, 1.0e-12));

    const TempFile wrong("wrong.tro", "RINEX\n");
    CHECK_THROWS_AS(readTropoReference(wrong.path, {"GOPE"}), ParseException);
}

TEST_CASE("MeteoSeries: times, interpolation and wrong data", "[gnss][tropo]")
{
    const TempFile file("meteo.csv", "\xEF\xBB\xBFtime;pressure_hpa;temperature_c\n2024-03-15T00:00Z;950;10\n"
                                     "2024-03-15 06:00:00;944;16\n2024-03-15 18:00;940;\n\n");
    const MeteoSeries m(file.path);
    REQUIRE(m.epochs().size() == 3);
    // UTC in the file, GPS time is 18 s ahead.
    const double day = 5 * 86400.0 + 18.0;
    CHECK_THAT(m.at({2305, day}).pressureHpa, WithinAbs(950.0, 1.0e-6));
    CHECK_THAT(m.at({2305, day + 7200.0}).pressureHpa, WithinAbs(948.0, 1.0e-6));
    CHECK_THAT(m.at({2305, day + 7200.0}).temperatureK, WithinAbs(285.15, 1.0e-6));
    CHECK(std::isnan(m.at({2305, day + 7200.0}).meanTempK));
    CHECK(std::isnan(m.at({2305, day + 36000.0}).pressureHpa));       // a gap of 12 hours
    CHECK(std::isnan(m.at({2305, day - 60.0}).pressureHpa));

    const TempFile other("meteo2.csv", "mjd,pressure_hpa,mean_temperature_k\n60384.25,950.5,270\n");
    CHECK_THAT(MeteoSeries(other.path).at({2305, day + 21600.0}).meanTempK, WithinAbs(270.0, 1.0e-9));

    const auto refuse = [](const std::string& text) {
        const TempFile bad("meteo3.csv", text);
        return MeteoSeries(bad.path);
    };
    CHECK_THROWS_AS(refuse("time;p\n2024-03-15 00:00;950\n"), ParseException);
    CHECK_THROWS_AS(refuse("time;pressure_hpa\n15.3.2024;950\n"), ParseException);
    CHECK_THROWS_AS(refuse("time;pressure_hpa\n2024-03-15 00:00;95x\n"), ParseException);
    CHECK_THROWS_AS(refuse("time;pressure_hpa\n2024-03-15 00:00;95000\n"), DataException);
    CHECK_THROWS_AS(refuse("time;pressure_hpa\n"), DataException);
}

TEST_CASE("Pressure at another height", "[gnss][tropo]")
{
    // Standard atmosphere: 1013.25 hPa and 15 deg C at the sea, 898.75 hPa at 1000 m.
    CHECK_THAT(pressureAtHeight(1013.25, 288.15, 1000.0), WithinAbs(898.75, 0.05));
    CHECK_THAT(pressureAtHeight(950.0, 280.0, 0.0), WithinAbs(950.0, 1.0e-12));
}

TEST_CASE("Mean troposphere of intervals", "[gnss][tropo]")
{
    std::vector<PppResult> epochs;
    for (int i = 0; i < 2 * 120 + 30; ++i) {        // 30 s, 2 hours and a quarter of the third one
        PppResult r;
        r.time      = {2305, 30.0 * i};
        r.valid     = true;
        r.ztdTotalM = 2.3 + (i < 120 ? 0.0 : 0.01) + (i % 2 == 0 ? 0.001 : -0.001);
        r.sigmaZtdM = 0.002;
        r.nSats     = 10;
        r.gradientM = {0.001, -0.002};
        epochs.push_back(r);
    }
    const auto means = meanTroposphere(epochs, 30.0, 60.0);
    REQUIRE(means.size() == 2);
    CHECK_THAT(means[0].time.sow, WithinAbs(1800.0, 1.0e-9));
    CHECK_THAT(means[1].ztdM, WithinAbs(2.31, 1.0e-9));
    CHECK_THAT(means[1].sigmaZtdM, WithinAbs(0.002, 1.0e-12));
    CHECK_THAT(means[1].scatterM, WithinAbs(0.001, 1.0e-5));
    CHECK_THAT(means[1].gradientM(1), WithinAbs(-0.002, 1.0e-12));

    TropoReference reference;
    for (const double sow : {1800.0, 5400.0}) {
        TropoReferenceEpoch e;
        e.time = {2305, sow};
        e.ztdM = sow < 3600.0 ? 2.299 : 2.307;
        reference.epochs.push_back(e);
    }
    const TropoComparison c = compareTroposphere(means, reference);
    CHECK(c.ztdM.n == 2);
    CHECK_THAT(c.ztdM.mean, WithinAbs(0.002, 1.0e-9));
    CHECK_THAT(c.ztdM.std, WithinAbs(std::sqrt(2.0) * 0.001, 1.0e-9));
    CHECK_THAT(c.ztdM.largest, WithinAbs(0.003, 1.0e-9));
    CHECK(c.gradientNorthM.n == 0);
}

TEST_CASE("Troposphere: known delays of synthetic observations are found", "[gnss][tropo]")
{
    // The data and their true troposphere are described in tools/samples/make_samples.py.
    const std::string input = LOKI_SAMPLES_INPUT;
    TropoAppConfig    cfg;
    cfg.protocolsDir = cfg.csvDir = std::filesystem::temp_directory_path() / "loki_test_tropo";
    std::filesystem::create_directories(cfg.csvDir);
    cfg.gnss.station              = "DEMO";
    cfg.gnss.constellations       = {"GPS"};
    cfg.gnss.elevationMaskDeg     = 5.0;
    cfg.gnss.obsFile              = input + "gnss_tropo.rnx";
    cfg.gnss.ppp.sp3File          = input + "gnss_tropo.sp3";
    cfg.gnss.ppp.clkFile          = input + "gnss_tropo.clk";
    cfg.tropo.zenithNoiseMm       = 20.0;
    cfg.tropo.meteo.antennaAboveM = 10.0;

    const ObsFile obs = loadObservations(cfg.gnss, {});
    TropoInputs   in;
    in.obs      = &obs;
    in.products = loadPreciseProducts(cfg.gnss);
    in.meteo.emplace(input + "gnss_tropo_weather.csv");
    in.references.push_back(readTropoReference(input + "gnss_tropo.tro", {"DEMO"}));
    REQUIRE(in.references.front().solution == "gnss_tropo");
    const TropoFindings f = TropoAnalyzer(cfg).run(std::move(in));
    std::filesystem::remove_all(cfg.csvDir);

    REQUIRE(f.intervals.size() == 6);
    for (const auto& i : f.intervals) {
        const double hour = std::fmod(i.time.sow, 86400.0) / 3600.0;
        const double wet  = 0.100 + 0.060 * std::clamp(hour - 4.0, 0.0, 1.0);
        CHECK_THAT(i.pressureHpa, WithinAbs(965.0 - 0.5 * hour, 0.02));
        CHECK_THAT(i.zwdM, WithinAbs(wet, 0.003));
        CHECK_THAT(i.zhdM, WithinAbs(SaastamoinenModel::zhdFromPressure(965.0 - 0.5 * hour, f.latitudeRad, 400.0), 1.0e-4));
        CHECK_THAT(i.iwvKgM2, WithinAbs(IwvConverter::zwdToIwv(wet, i.meanTempK), 0.5));
        CHECK_THAT(i.gradientM(0), WithinAbs(0.0010, 0.0001));
        CHECK_THAT(i.gradientM(1), WithinAbs(-0.0005, 0.0001));
    }
    CHECK_THAT(f.heightM, WithinAbs(400.0, 0.01));
    REQUIRE(f.comparisons.size() == 1);
    CHECK(f.comparisons.front().ztdM.n == 6);
}
