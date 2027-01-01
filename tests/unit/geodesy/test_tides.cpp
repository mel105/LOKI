#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <loki/core/exceptions.hpp>
#include <loki/geodesy/deformationConfigLoader.hpp>
#include <loki/geodesy/oceanTide.hpp>
#include <loki/geodesy/solidTide.hpp>
#include <loki/geodesy/tideAnalyzer.hpp>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <numbers>
#include <string>
#include <vector>

using namespace loki;
using namespace loki::geodesy;
using Catch::Matchers::ContainsSubstring;
using Catch::Matchers::WithinAbs;

namespace {

constexpr double DAY = 86400.0, HOUR = 3600.0;

/// Test case of the program HARDISP, published in its header by the IERS Conventions Center.
const char* BLQ = R"(
  ONSALA    
$$ CSR4.0_f_PP ID: 2009-06-25 17:43:24
$$ Computed by OLMPP by H G Scherneck, Onsala Space Observatory, 2009
$$ Onsala,                              lon/lat:   11.9264   57.3958    0.00
  .00352 .00123 .00080 .00032 .00187 .00112 .00063 .00003 .00082 .00044 .00037
  .00144 .00035 .00035 .00008 .00053 .00049 .00018 .00009 .00012 .00005 .00006
  .00086 .00023 .00023 .00006 .00029 .00028 .00010 .00007 .00004 .00002 .00001
   -64.7  -52.0  -96.2  -55.2  -58.8 -151.4  -65.6 -138.1    8.4    5.2    2.1
    85.5  114.5   56.5  113.6   99.4   19.1   94.1  -10.4 -167.4 -170.0 -177.7
   109.5  147.0   92.7  148.8   50.5  -55.1   36.4 -170.4  -15.0    2.3    5.2
  REYKJAVIK 
$$ CSR4.0_f_PP ID: 2009-06-25 20:02:03
$$ Computed by OLMPP by H G Scherneck, Onsala Space Observatory, 2009
$$ Reykjavik,                           lon/lat:   64.1388  -21.9555    0.00
  .02359 .01481 .00448 .00419 .00273 .00033 .00088 .00005 .00081 .00034 .00034
  .00514 .00280 .00089 .00078 .00106 .00074 .00035 .00018 .00004 .00001 .00003
  .00209 .00077 .00051 .00021 .00151 .00066 .00047 .00019 .00014 .00008 .00006
    78.5  102.3   76.3  104.1  -52.0 -160.4  -52.6 -128.0 -174.8 -175.7 -178.1
    54.2   93.8   38.9   96.9    2.3  -12.5    3.1  -31.6 -144.4 -122.6 -173.5
   156.2 -167.1  141.9 -164.9  155.9  178.7  155.6 -168.5  177.7  178.7  179.7
)";

/// Results of HARDISP from 2009-06-25 01:10:45 UTC by one hour: up, south, west [m].
constexpr std::array<std::array<double, 3>, 24> ONSALA{{
    {0.003094, -0.001538, -0.000895},
    {0.001812, -0.000950, -0.000193},
    {0.000218, -0.000248, 0.000421},
    {-0.001104, 0.000404, 0.000741},
    {-0.001668, 0.000863, 0.000646},
    {-0.001209, 0.001042, 0.000137},
    {0.000235, 0.000926, -0.000667},
    {0.002337, 0.000580, -0.001555},
    {0.004554, 0.000125, -0.002278},
    {0.006271, -0.000291, -0.002615},
    {0.006955, -0.000537, -0.002430},
    {0.006299, -0.000526, -0.001706},
    {0.004305, -0.000244, -0.000559},
    {0.001294, 0.000245, 0.000793},
    {-0.002163, 0.000819, 0.002075},
    {-0.005375, 0.001326, 0.003024},
    {-0.007695, 0.001622, 0.003448},
    {-0.008669, 0.001610, 0.003272},
    {-0.008143, 0.001262, 0.002557},
    {-0.006290, 0.000633, 0.001477},
    {-0.003566, -0.000155, 0.000282},
    {-0.000593, -0.000941, -0.000766},
    {0.001992, -0.001561, -0.001457},
    {0.003689, -0.001889, -0.001680}
}};
constexpr std::array<std::array<double, 3>, 24> REYKJAVIK{{
    {-0.005940, -0.001245, -0.000278},
    {0.013516, -0.001086, 0.003212},
    {0.029599, -0.000353, 0.005483},
    {0.038468, 0.000699, 0.005997},
    {0.038098, 0.001721, 0.004690},
    {0.028780, 0.002363, 0.001974},
    {0.013016, 0.002371, -0.001369},
    {-0.005124, 0.001653, -0.004390},
    {-0.021047, 0.000310, -0.006225},
    {-0.030799, -0.001383, -0.006313},
    {-0.032056, -0.003048, -0.004549},
    {-0.024698, -0.004288, -0.001314},
    {-0.010814, -0.004794, 0.002623},
    {0.005849, -0.004416, 0.006291},
    {0.020857, -0.003208, 0.008766},
    {0.030226, -0.001413, 0.009402},
    {0.031437, 0.000594, 0.007996},
    {0.024079, 0.002389, 0.004844},
    {0.009945, 0.003606, 0.000663},
    {-0.007426, 0.004022, -0.003581},
    {-0.023652, 0.003601, -0.006911},
    {-0.034618, 0.002505, -0.008585},
    {-0.037515, 0.001044, -0.008270},
    {-0.031544, -0.000402, -0.006125}
}};

/// Directory with INPUT, deleted at the end.
struct Workspace {
    std::filesystem::path root;

    explicit Workspace(const std::string& name) : root(std::filesystem::temp_directory_path() / ("loki_tide_" + name))
    {
        std::filesystem::remove_all(root);
        std::filesystem::create_directories(root / "INPUT");
    }
    ~Workspace()
    {
        std::error_code ignored;
        std::filesystem::remove_all(root, ignored);
    }
    Workspace(const Workspace&)            = delete;
    Workspace& operator=(const Workspace&) = delete;

    void write(const std::string& file, const std::string& text) const
    {
        std::ofstream(root / "INPUT" / file, std::ios::binary) << text;
    }

    [[nodiscard]] DeformationAppConfig config(nlohmann::json tide) const
    {
        DeformationAppConfig cfg;
        cfg.workspace    = root;
        cfg.protocolsDir = root / "PROTOCOLS";
        cfg.csvDir       = root / "CSV";
        if (!tide.contains("file")) tide["file"] = "points.csv";
        if (!tide.contains("start")) tide["start"] = "2024-01-01 00:00";
        cfg.deformation = DeformationConfigLoader::parse({{"task", "tide"}, {"tide", tide}});
        return cfg;
    }
};

Eigen::Vector3d solidAt(const GeodPoint& place, const SkyTime& time)
{
    const EarthOrientation earth(time, time.plusSeconds(DAY));
    return SolidTide(place).movement(tideRaisers(time, earth)).total();
}

} // namespace

TEST_CASE("Ocean tide agrees with the program of the IERS", "[tides]")
{
    const Workspace w("hardisp");
    w.write("iers.blq", BLQ);
    const std::vector<OceanLoading> stations = readBlq(w.root / "INPUT" / "iers.blq");
    REQUIRE(stations.size() == 2);
    REQUIRE(stations[0].station == "ONSALA");
    REQUIRE(stations[0].place.has_value());
    REQUIRE_THAT(stations[0].place->x(), WithinAbs(57.3958, 1e-9));
    REQUIRE_THAT(stations[1].amplitude(2, 4), WithinAbs(0.00151, 1e-12));
    REQUIRE_THAT(stations[1].phase(1, 7), WithinAbs(-31.6, 1e-12));

    const SkyTime start({2009, 6, 25, 1, 10, 45.0}, TimeScale::UTC);
    for (std::size_t k = 0; k < 2; ++k) {
        const OceanTide tide(stations[k]);
        const auto&     expected = k == 0 ? ONSALA : REYKJAVIK;
        for (std::size_t i = 0; i < expected.size(); ++i) {
            const auto m = tide.movement(doodsonArguments(start.plusSeconds(HOUR * static_cast<double>(i))));
            constexpr double TOLERANCE = 2.5e-6;        // HARDISP works with 7 digits and prints 6 decimals
            REQUIRE_THAT(m.z(), WithinAbs(expected[i][0], TOLERANCE));
            REQUIRE_THAT(-m.y(), WithinAbs(expected[i][1], TOLERANCE));
            REQUIRE_THAT(-m.x(), WithinAbs(expected[i][2], TOLERANCE));
        }
    }
}

TEST_CASE("Solid Earth tide agrees with pyTMD", "[tides]")
{
    // pyTMD 3.1.0 with the same Moon and Sun and with the right longitude of the Moon in step 2.
    struct Reference {
        GeodPoint       place;
        double          hours;
        Eigen::Vector3d enu;
    };
    const std::vector<Reference> references{
        {{48.15, 17.1, 0.0}, 0.0, {0.023356, -0.035605, 0.080993}},
        {{48.15, 17.1, 0.0}, 605.0, {-0.037620, 0.008276, -0.094935}},
        {{-33.0, -70.0, 0.0}, 0.0, {-0.036455, 0.007730, -0.027560}},
        {{-33.0, -70.0, 0.0}, 605.0, {0.003091, 0.058985, 0.017503}},
        {{78.9, 11.9, 0.0}, 0.0, {0.015014, -0.037106, -0.068716}},
        {{78.9, 11.9, 0.0}, 605.0, {-0.044551, -0.004281, -0.080464}},
    };
    const SkyTime start({2024, 1, 1, 0, 0, 0.0}, TimeScale::UTC);
    for (const Reference& r : references) {
        const Eigen::Vector3d m = solidAt(r.place, start.plusSeconds(r.hours * HOUR));
        REQUIRE_THAT((m - r.enu).norm(), WithinAbs(0.0, 2.5e-5));
    }
}

TEST_CASE("Solid Earth tide follows the Moon and keeps its mean", "[tides]")
{
    const SkyTime          start({2024, 1, 1, 0, 0, 0.0}, TimeScale::UTC);
    const EarthOrientation earth(start, start.plusSeconds(366.0 * DAY));

    SECTION("the mean of a year is the permanent part")
    {
        for (const double lat : {-60.0, 0.0, 48.0}) {
            const SolidTide tide({lat, 17.0, 0.0});
            Eigen::Vector3d sum   = Eigen::Vector3d::Zero();
            constexpr int   COUNT = 365 * 24 + 6;
            // The tide of the node of the Moon has 18.6 years, it looks like a part of the mean.
            const double node = doodsonArguments(start.plusSeconds(183.0 * DAY))[4];
            const double slow = 1.0 - 0.027929 / 0.31460 * std::cos(node);
            for (int i = 0; i < COUNT; ++i) sum += tide.movement(tideRaisers(start.plusSeconds(HOUR * i), earth)).total();
            REQUIRE_THAT((sum / COUNT - slow * tide.permanent()).norm(), WithinAbs(0.0, 1.0e-3));
        }
        REQUIRE_THAT(SolidTide({0.0, 0.0, 0.0}).permanent().z(), WithinAbs(0.0602, 2e-4));
        REQUIRE_THAT(SolidTide({90.0, 0.0, 0.0}).permanent().z(), WithinAbs(-0.1204, 2e-4));
    }
    SECTION("the place under the Moon is high, both poles agree from all sides")
    {
        const TideRaisers raisers = tideRaisers(start, earth);
        const double      lat     = std::asin(raisers.moon.z() / raisers.moon.norm()) * 180.0 / std::numbers::pi;
        const double      lon     = std::atan2(raisers.moon.y(), raisers.moon.x()) * 180.0 / std::numbers::pi;
        const auto        up      = [&](double a, double b) { return SolidTide({a, b, 0.0}).movement(raisers).moon.z(); };
        REQUIRE(up(lat, lon) > 0.15);
        REQUIRE(up(-lat, lon + 180.0) > 0.15);
        REQUIRE(up(0.0, lon + 90.0) < -0.08);
        REQUIRE_THAT(up(90.0, 0.0) - up(90.0, 120.0), WithinAbs(0.0, 1e-12));
    }
}

TEST_CASE("Files of points and of the ocean loading are checked", "[tides]")
{
    const Workspace w("files");
    w.write("points.csv", "# comment\nOnsala;57.3958;11.9264\nREYKJAVIK;64.1388;-21.9555;50\n");
    w.write("iers.blq", BLQ);
    const TideData data = loadTides(w.config({{"ocean_file", "iers.blq"}}));
    REQUIRE(data.points.size() == 2);
    REQUIRE(data.points[0].ocean->station == "ONSALA");
    REQUIRE_THAT(data.points[1].place.h, WithinAbs(50.0, 1e-12));

    w.write("other.csv", "Bratislava;48.1;17.1\n");
    REQUIRE_THROWS_AS(loadTides(w.config({{"file", "other.csv"}, {"ocean_file", "iers.blq"}})), DataException);
    w.write("twice.csv", "A;48.1;17.1\na;48.1;17.1\n");
    REQUIRE_THROWS_AS(loadTides(w.config({{"file", "twice.csv"}})), DataException);
    w.write("range.csv", "A;148.1;17.1\n");
    REQUIRE_THROWS_AS(loadTides(w.config({{"file", "range.csv"}})), ParseException);

    const std::string row = " 1 2 3 4 5 6 7 8 9 10 11\n";
    const auto        broken = [&](const std::string& text, const std::string& message) {
        w.write("broken.blq", text);
        REQUIRE_THROWS_WITH(readBlq(w.root / "INPUT" / "broken.blq"), ContainsSubstring(message));
    };
    broken("A\n" + row + row, "needs 3 lines");
    broken("A\n" + row + row + "B\n", "needs 3 lines");
    broken("A\n 1 2 3\n", "11 numbers");
    broken("A\n 1 2 x\n", "'x' is not a number");
    broken("$$ COLUMN ORDER: S2 M2\n", "order of the tides");
    broken("$$ nothing\n", "No stations");
    REQUIRE_THROWS_AS(readBlq(w.root / "none.blq"), FileNotFoundException);

    for (const nlohmann::json& wrong : std::vector<nlohmann::json>{
             {{"days", 0.0}}, {{"days", 500.0}}, {{"step_minutes", 0.0}}, {{"start", ""}}, {{"permanent", "no"}},
             {{"time_zone", "Mars"}}, {{"days", 0.5}, {"step_minutes", 1000.0}}}) {
        REQUIRE_THROWS_AS(w.config(wrong), ConfigException);
    }
}

TEST_CASE("TideAnalyzer adds the parts and writes the tables", "[tides]")
{
    const Workspace w("run");
    w.write("points.csv", "Onsala;57.3958;11.9264\nReykjavik;64.1388;-21.9555\n");
    w.write("iers.blq", BLQ);
    const nlohmann::json settings{{"ocean_file", "iers.blq"}, {"days", 4.0}, {"step_minutes", 60.0}, {"time_zone", "CET"}};
    const DeformationAppConfig cfg  = w.config(settings);
    const TideData             data = loadTides(cfg);
    const TideResult           r    = TideAnalyzer(cfg).run(data);
    REQUIRE(r.times.size() == 97);
    REQUIRE(r.times.front().text(TimeScale::UTC, 0) == "2023-12-31 23:00:00");
    const TideSeries& s = r.series[1];
    REQUIRE_THAT((s.total[5] - s.solid[5].total() - s.ocean[5]).norm(), WithinAbs(0.0, 1e-15));
    REQUIRE(s.ocean[5].norm() > 1e-4);

    nlohmann::json removed = settings;
    removed["permanent"]   = "remove";
    const TideResult q     = TideAnalyzer(w.config(removed)).estimate(data);
    REQUIRE_THAT((q.series[1].total[7] + s.permanent - s.total[7]).norm(), WithinAbs(0.0, 1e-15));

    // The globe is drawn for the time when the first point is the highest.
    const auto highest = std::max_element(r.series[0].total.begin(), r.series[0].total.end(),
                                          [](const auto& a, const auto& b) { return a.z() < b.z(); });
    REQUIRE_THAT(r.globe.time.secondsSince(r.times[static_cast<std::size_t>(highest - r.series[0].total.begin())]),
                 WithinAbs(0.0, 1e-6));
    REQUIRE(r.globe.up.size() == r.globe.places.size());

    REQUIRE(std::filesystem::exists(w.root / "CSV" / "deformation_points_tide.csv"));
    REQUIRE(std::filesystem::exists(w.root / "CSV" / "deformation_points_globe.csv"));
    std::ifstream     f(w.root / "PROTOCOLS" / "deformation_points_protocol.txt");
    const std::string text((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    REQUIRE_THAT(text, ContainsSubstring("LOKI DEFORMATION PROTOCOL -- TIDES") && ContainsSubstring("DIFFERENCE FROM Onsala")
                           && ContainsSubstring("STRONG AND WEAK TIDES"));

    nlohmann::json many     = settings;
    many["days"]            = 400.0;
    many["step_minutes"]    = 0.5;
    REQUIRE_THROWS_AS(TideAnalyzer(w.config(many)).estimate(data), DataException);
}
