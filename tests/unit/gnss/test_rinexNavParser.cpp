#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <loki/gnss/gnssTypes.hpp>
#include <loki/gnss/rinexNavParser.hpp>
#include <loki/core/exceptions.hpp>

#include <array>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

using namespace loki;
using namespace loki::gnss;
using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinRel;

namespace {

// One RINEX value: D19.12 (Fortran exponent letter D, as many producers write).
std::string d19(double v)
{
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%19.12E", v);
    std::string s(buf);
    for (char& c : s) {
        if (c == 'E') c = 'D';
    }
    return s;
}

// Header line padded to 60 columns followed by the 20-column label.
std::string headerLine(const std::string& content, const std::string& label)
{
    std::string s = content;
    s.resize(60, ' ');
    return s + label;
}

// Broadcast orbit line: 4X, 4D19.12.
std::string orbitLine(const std::array<double, 4>& v)
{
    return "    " + d19(v[0]) + d19(v[1]) + d19(v[2]) + d19(v[3]);
}

// Synthetic GPS LNAV record values (plausible magnitudes, not a real satellite).
constexpr double AF0 = -1.234567890123e-04;
constexpr double AF1 = -3.410605131648e-12;
constexpr double IODE = 45.0, CRS = -12.5, DELTA_N = 4.5e-09, M0 = 1.2345;
constexpr double CUC = -6.5e-07, ECC = 0.0123, CUS = 8.9e-06, SQRT_A = 5153.6543;
constexpr double TOE = 432000.0, CIC = 1.1e-07, OMEGA0 = -2.1, CIS = -5.0e-08;
constexpr double I0 = 0.96, CRC = 210.75, OMEGA = 0.75, OMEGA_DOT = -8.0e-09;
constexpr double IDOT = 1.0e-10, WEEK = 2305.0;
constexpr double URA = 2.0, HEALTH = 0.0, TGD = -1.1641532183e-08, IODC = 45.0;

// tag: unique per test case -- CTest runs test cases in parallel, and a
// shared file name lets one case read the file while another rewrites it.
std::string writeNavFile(int health, const std::string& tag)
{
    std::vector<std::string> lines;
    lines.push_back(headerLine("     3.04           N: GNSS NAV DATA    M: MIXED", "RINEX VERSION / TYPE"));
    lines.push_back(headerLine("GPSA   1.1176D-08  7.4506D-09 -5.9605D-08 -5.9605D-08", "IONOSPHERIC CORR"));
    lines.push_back(headerLine("GPSB   9.0112D+04  4.9152D+04 -1.3107D+05 -3.2768D+05", "IONOSPHERIC CORR"));
    lines.push_back(headerLine("", "END OF HEADER"));
    lines.push_back("G07 2024 03 15 00 00 00" + d19(AF0) + d19(AF1) + d19(0.0));
    lines.push_back(orbitLine({IODE, CRS, DELTA_N, M0}));
    lines.push_back(orbitLine({CUC, ECC, CUS, SQRT_A}));
    lines.push_back(orbitLine({TOE, CIC, OMEGA0, CIS}));
    lines.push_back(orbitLine({I0, CRC, OMEGA, OMEGA_DOT}));
    lines.push_back(orbitLine({IDOT, 1.0, WEEK, 0.0}));
    lines.push_back(orbitLine({URA, static_cast<double>(health), TGD, IODC}));
    lines.push_back(orbitLine({TOE - 30.0, 4.0, 0.0, 0.0}));

    const auto path = std::filesystem::temp_directory_path()
                    / ("loki_test_nav_" + tag + ".rnx");
    std::ofstream ofs(path);
    for (const auto& l : lines) {
        ofs << l << "\n";
    }
    return path.string();
}

} // namespace

TEST_CASE("RinexNavParser: RINEX 3 GPS record fields", "[gnss][rinex][nav]")
{
    const auto nav = RinexNavParser{}.parse(writeNavFile(0, "fields"));
    REQUIRE(nav.rinexVersion == "3.04");
    REQUIRE(nav.gpsEph.size() == 1);

    const auto& e = nav.gpsEph.front();
    REQUIRE(e.prn == 7);
    REQUIRE_THAT(e.af0,      WithinRel(AF0, 1.0e-12));
    REQUIRE_THAT(e.af1,      WithinRel(AF1, 1.0e-12));
    REQUIRE_THAT(e.IODE,     WithinAbs(IODE, 1.0e-12));
    REQUIRE_THAT(e.Crs,      WithinRel(CRS, 1.0e-12));
    REQUIRE_THAT(e.deltaN,   WithinRel(DELTA_N, 1.0e-12));
    REQUIRE_THAT(e.M0,       WithinRel(M0, 1.0e-12));
    REQUIRE_THAT(e.e,        WithinRel(ECC, 1.0e-12));
    REQUIRE_THAT(e.sqrtA,    WithinRel(SQRT_A, 1.0e-12));
    REQUIRE_THAT(e.Omega0,   WithinRel(OMEGA0, 1.0e-12));
    REQUIRE_THAT(e.i0,       WithinRel(I0, 1.0e-12));
    REQUIRE_THAT(e.omega,    WithinRel(OMEGA, 1.0e-12));
    REQUIRE_THAT(e.OmegaDot, WithinRel(OMEGA_DOT, 1.0e-12));
    REQUIRE_THAT(e.IDOT,     WithinRel(IDOT, 1.0e-12));
    REQUIRE_THAT(e.TGD,      WithinRel(TGD, 1.0e-12));
    REQUIRE(e.SVhealth == 0);
    REQUIRE_THAT(e.fitInterval, WithinAbs(4.0, 1.0e-12));
}

TEST_CASE("RinexNavParser: toc and toe in GPS time", "[gnss][rinex][nav]")
{
    // 2024-03-15 00:00:00 GPS time = Friday of GPS week 2305 -> sow 5 * 86400.
    const auto nav = RinexNavParser{}.parse(writeNavFile(0, "time"));
    const auto& e = nav.gpsEph.front();
    REQUIRE(e.toc.week == 2305);
    REQUIRE_THAT(e.toc.sow, WithinAbs(432000.0, 1.0e-6));
    REQUIRE(e.toe.week == 2305);
    REQUIRE_THAT(e.toe.sow, WithinAbs(TOE, 1.0e-6));
}

TEST_CASE("RinexNavParser: Klobuchar coefficients from the header", "[gnss][rinex][nav]")
{
    const auto nav = RinexNavParser{}.parse(writeNavFile(0, "klobuchar"));
    REQUIRE_THAT(nav.ionoAlpha[0], WithinRel(1.1176e-08, 1.0e-9));
    REQUIRE_THAT(nav.ionoAlpha[3], WithinRel(-5.9605e-08, 1.0e-9));
    REQUIRE_THAT(nav.ionoBeta[0],  WithinRel(9.0112e+04, 1.0e-9));
    REQUIRE_THAT(nav.ionoBeta[3],  WithinRel(-3.2768e+05, 1.0e-9));
}

TEST_CASE("RinexNavParser: skipUnhealthy drops unhealthy satellites", "[gnss][rinex][nav]")
{
    const auto path = writeNavFile(1, "unhealthy");
    REQUIRE(RinexNavParser{}.parse(path).gpsEph.size() == 1);
    REQUIRE(RinexNavParser{RinexNavParser::Config{true}}.parse(path).gpsEph.empty());
}

TEST_CASE("RinexNavParser: missing file throws FileNotFoundException", "[gnss][rinex][nav]")
{
    REQUIRE_THROWS_AS(RinexNavParser{}.parse("/no/such/dir/brdc.rnx"), FileNotFoundException);
}
