#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <loki/gnss/gnssTypes.hpp>
#include <loki/gnss/gnssUtils.hpp>
#include <loki/gnss/keplerOrbit.hpp>
#include <loki/gnss/rinexNavParser.hpp>
#include <loki/core/exceptions.hpp>

#include <array>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <numbers>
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

TEST_CASE("Navigation messages of GLONASS and BeiDou agree with precise orbits", "[gnss][rinex][nav][orbit]")
{
    // Real messages of 2024-03-15 (IGS file BRDC); positions from the precise orbits of CODE (MGEX final).
    const std::string messages =
    "R01 2024 03 15 11 45 00 7.973425090313E-05 9.094947017729E-13 4.734000000000E+05\n"
    "     2.883657226562E+02 5.217132568359E-01-9.313225746155E-10 0.000000000000E+00\n"
    "    -2.120709472656E+04-1.874099731445E+00 0.000000000000E+00 1.000000000000E+00\n"
    "     1.419136376953E+04-2.811064720154E+00-2.793967723846E-09 0.000000000000E+00\n"
    "C03 2024 03 15 12 00 00 5.715072620660E-05 3.637179446510E-11 0.000000000000E+00\n"
    "     1.000000000000E+00-3.561562500000E+02 1.124439694570E-08 1.329220180520E+00\n"
    "    -1.134956255560E-05 9.348272578790E-04-1.257378607990E-05 6.493394092560E+03\n"
    "     4.752000000000E+05-2.742744982240E-07-2.462360348220E-01 1.303851604460E-08\n"
    "     8.474326018270E-02 3.894218750000E+02-2.202157198130E+00-1.034221650910E-08\n"
    "    -7.428880871280E-11 0.000000000000E+00 9.490000000000E+02 0.000000000000E+00\n"
    "     2.000000000000E+00 0.000000000000E+00 2.299999968260E-09-8.100000000000E-09\n"
    "     4.752000000000E+05 0.000000000000E+00\n"
    "C20 2024 03 15 12 00 00-2.591150114313E-04-3.815703308874E-11 0.000000000000E+00\n"
    "     1.000000000000E+00-2.132812500000E+01 3.619793636077E-09 1.953368725282E+00\n"
    "    -1.248903572559E-06 8.494119392708E-04 8.014030754566E-06 5.282630249023E+03\n"
    "     4.752000000000E+05-1.443549990654E-08-1.356753561272E+00 5.122274160385E-09\n"
    "     9.768276123109E-01 2.060156250000E+02-5.834602140427E-01-6.650634168465E-09\n"
    "     5.003779856087E-10 0.000000000000E+00 9.490000000000E+02\n"
    "     2.000000000000E+00 0.000000000000E+00 1.190000000000E-08 1.190000000000E-08\n"
    "     4.752000000000E+05 1.000000000000E+00\n";
    const auto path = std::filesystem::temp_directory_path() / "loki_test_nav_mixed.rnx";
    {
        std::ofstream ofs(path);
        ofs << headerLine("     3.04           N: GNSS NAV DATA    M: MIXED", "RINEX VERSION / TYPE") << "\n"
            << headerLine("", "END OF HEADER") << "\n" << messages;
    }
    const NavFile nav  = RinexNavParser{}.parse(path.string());
    const GpsTime noon = gpsTimeFromCalendar(2024, 3, 15, 12, 0, 0.0);
    REQUIRE(nav.gloEph.size() == 1);
    REQUIRE(nav.bdsEph.size() == 2);

    const auto distance = [&](GnssSystem system, int prn, const GpsTime& t, double x, double y, double z) {
        const SatState s = KeplerOrbit::compute(nav, system, prn, t);
        REQUIRE(s.valid);
        return std::hypot(s.x - x, s.y - y, s.z - z);
    };
    // The messages refer to the antenna, the precise orbits to the centre of mass.
    REQUIRE(distance(GnssSystem::GLONASS, 1, noon, 644729.698, -22727322.710, 11587494.461) < 6.0);
    REQUIRE(distance(GnssSystem::BEIDOU, 20, noon, -15866923.216, 3698934.783, 22667052.187) < 4.0);
    REQUIRE(distance(GnssSystem::BEIDOU, 20, shiftTime(noon, 3600.0),
                     -15957578.386, -5671911.143, 22202289.188) < 4.0);

    // C03 is geostationary at 110.5 deg E; it is not in the precise orbits.
    for (const double hours : {0.0, 1.0}) {
        const SatState s = KeplerOrbit::compute(nav, GnssSystem::BEIDOU, 3, shiftTime(noon, hours * 3600.0));
        REQUIRE(s.valid);
        REQUIRE_THAT(std::atan2(s.y, s.x) * 180.0 / std::numbers::pi, WithinAbs(110.5, 0.5));
        REQUIRE_THAT(std::hypot(s.x, s.y, s.z), WithinAbs(4.2164e7, 1.0e5));
        REQUIRE(std::abs(s.z) < 3.0e6);
    }
}

TEST_CASE("gpsTimeFromCalendar: days around the end of February", "[gnss][rinex]")
{
    const GpsTime march = gpsTimeFromCalendar(2024, 3, 1, 0, 0, 0.0);      // leap year
    REQUIRE(march.week == 2303);
    REQUIRE_THAT(march.sow, WithinAbs(432000.0, 1.0e-9));
    REQUIRE_THAT(march.totalSeconds() - gpsTimeFromCalendar(2024, 2, 28, 0, 0, 0.0).totalSeconds(),
                 WithinAbs(2 * 86400.0, 1.0e-6));
    REQUIRE_THAT(gpsTimeFromCalendar(2023, 3, 1, 0, 0, 0.0).totalSeconds()
                 - gpsTimeFromCalendar(2023, 2, 28, 0, 0, 0.0).totalSeconds(), WithinAbs(86400.0, 1.0e-6));
    REQUIRE(gpsMinusUtc(march) == 18.0);
    REQUIRE_THROWS_AS(gpsTimeFromCalendar(2023, 2, 29, 0, 0, 0.0), loki::ParseException);
}
