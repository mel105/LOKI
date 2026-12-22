#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include "loki/gnss/antexParser.hpp"
#include "loki/gnss/clkParser.hpp"
#include "loki/core/exceptions.hpp"
#include "loki/gnss/gzipReader.hpp"
#include "loki/gnss/obsBiasParser.hpp"

#include <filesystem>
#include <fstream>
#include <string>

// =============================================================================
// test_gnssProductParsers.cpp
//
// Regression tests for the precise-product parsers used by PPP:
//   - ClkParser must store the bare satellite / station name ("G20"), not a
//     fixed-width slice that contains the year digits ("G20  202").
//   - AntexParser must read the frequency label ("G01") from columns 4-6 and
//     the VALID FROM / VALID UNTIL window of satellite antennas.
//   - OsbFile::hasBias must tell a missing record apart from a zero bias.
//   - AntexParser must store NOAZI / azimuth PCV rows with their grid, and
//     pcvMm() must interpolate on that grid.
// =============================================================================

using Catch::Matchers::WithinAbs;

namespace {

std::string writeTemp(const std::string& name, const std::string& content)
{
    const auto path = std::filesystem::temp_directory_path() / name;
    std::ofstream f(path);
    f << content;
    return path.string();
}

} // namespace

TEST_CASE("ClkParser stores bare satellite and station names", "[gnss][clk]")
{
    const std::string clk =
        "     3.00           C                                       RINEX VERSION / TYPE\n"
        "                                                            END OF HEADER\n"
        "AS G20  2024 03 15 00 00  0.000000  2    3.839182835920e-04  7.656714204090e-12\n"
        "AS G05  2024 03 15 00 00 30.000000  2   -1.654160000000e-04  7.592724100420e-12\n"
        "AR GOPE 2024 03 15 00 00  0.000000  1   -3.561370000000e-04\n";

    const loki::gnss::ClkFile out =
        loki::gnss::ClkParser{}.parse(writeTemp("loki_test_clk.clk", clk));

    REQUIRE(out.records.size() == 3);
    CHECK(out.records[0].name == "G20");
    CHECK(out.records[1].name == "G05");
    CHECK(out.records[2].name == "GOPE");
    CHECK_THAT(out.records[0].bias, WithinAbs(3.839182835920e-04, 1.0e-16));
    CHECK_THAT(out.records[1].bias, WithinAbs(-1.654160000000e-04, 1.0e-16));
    CHECK_THAT(out.records[1].time.sow - out.records[0].time.sow,
               WithinAbs(30.0, 1.0e-9));
}

TEST_CASE("AntexParser reads frequency labels, PCO and validity", "[gnss][antex]")
{
    const std::string atx =
        "     1.4            M                                       ANTEX VERSION / SYST\n"
        "                                                            END OF HEADER\n"
        "                                                            START OF ANTENNA\n"
        "BLOCK IIF           G01                 G063      2011-036A TYPE / SERIAL NO\n"
        "  2011     7    16     0     0    0.0000000                 VALID FROM\n"
        "  2024     4    11    23    59   59.9999999                 VALID UNTIL\n"
        "   G01                                                      START OF FREQUENCY\n"
        "    394.00      0.00   1421.47                              NORTH / EAST / UP\n"
        "   NOAZI    6.10    4.40    2.80\n"
        "   G01                                                      END OF FREQUENCY\n"
        "   G02                                                      START OF FREQUENCY\n"
        "    394.00      0.00   1421.47                              NORTH / EAST / UP\n"
        "   NOAZI    6.10    4.40    2.80\n"
        "   G02                                                      END OF FREQUENCY\n"
        "                                                            END OF ANTENNA\n"
        "                                                            START OF ANTENNA\n"
        "TPSCR.G3        TPSH                                        TYPE / SERIAL NO\n"
        "   G01                                                      START OF FREQUENCY\n"
        "      0.72     -0.53     71.43                              NORTH / EAST / UP\n"
        "   NOAZI    0.00   -0.10\n"
        "   G01                                                      END OF FREQUENCY\n"
        "                                                            END OF ANTENNA\n";

    const loki::gnss::AntexFile out =
        loki::gnss::AntexParser{}.parse(writeTemp("loki_test_antex.atx", atx));

    REQUIRE(out.antennas.size() == 2);

    const auto& sat = out.antennas[0];
    CHECK(sat.satellite);
    CHECK(sat.antennaType == "BLOCK IIF");
    CHECK(sat.serialNo == "G01");
    CHECK(sat.svCode == "G063");
    REQUIRE(sat.freqs.size() == 2);
    CHECK(sat.freqs[0].obsCode == "G01");
    CHECK(sat.freqs[1].obsCode == "G02");
    CHECK_THAT(sat.freqs[0].pcoN, WithinAbs(394.00, 1.0e-9));
    CHECK_THAT(sat.freqs[0].pcoU, WithinAbs(1421.47, 1.0e-9));

    // 2024-03-15 00:00 GPS: GPS week 2305, day 5.
    constexpr double T_2024_075 = 2305.0 * 604800.0 + 5.0 * 86400.0;
    // 2024-05-01 00:00 GPS: after VALID UNTIL.
    constexpr double T_2024_122 = 2312.0 * 604800.0 + 3.0 * 86400.0;
    CHECK(sat.isValidAt(T_2024_075));
    CHECK_FALSE(sat.isValidAt(T_2024_122));

    const auto& rcv = out.antennas[1];
    CHECK_FALSE(rcv.satellite);
    CHECK(rcv.antennaType == "TPSCR.G3        TPSH");
    REQUIRE(rcv.freqs.size() == 1);
    CHECK(rcv.freqs[0].obsCode == "G01");
    CHECK_THAT(rcv.freqs[0].pcoU, WithinAbs(71.43, 1.0e-9));
    CHECK(rcv.isValidAt(T_2024_075));
}

TEST_CASE("OsbFile distinguishes missing records from zero bias", "[gnss][osb]")
{
    const std::string content =
        "%=BIA 1.00 COD 2024:075:00000 COD 2024:075:00000 2024:076:00000 R 00000004\n"
        "+BIAS/SOLUTION\n"
        " OSB  E101 E11           C1C       2024:075:00000 2024:076:00000 ns"
        "                -13.0028      0.0000\n"
        " OSB  E101 E11           C5Q       2024:075:00000 2024:076:00000 ns"
        "                  0.0000      0.0000\n"
        "-BIAS/SOLUTION\n"
        "%=ENDBIA\n";
    const std::string path = writeTemp("loki_test_osb.bia", content);

    const loki::gnss::OsbFile osb = loki::gnss::ObsBiasParser{}.parse(path);
    std::filesystem::remove(path);

    CHECK(osb.hasBias(loki::gnss::GnssSystem::GALILEO, 11, "C1C"));
    CHECK(osb.hasBias(loki::gnss::GnssSystem::GALILEO, 11, "C5Q"));
    CHECK_FALSE(osb.hasBias(loki::gnss::GnssSystem::GALILEO, 11, "C5X"));
    CHECK_THAT(osb.getBiasNs(loki::gnss::GnssSystem::GALILEO, 11, "C1C"), WithinAbs(-13.0028, 1e-9));
    CHECK_THAT(osb.getBiasNs(loki::gnss::GnssSystem::GALILEO, 11, "C5Q"), WithinAbs(0.0, 1e-12));
}

TEST_CASE("AntexParser stores the PCV grid and pcvMm interpolates it", "[gnss][antex]")
{
    const std::string atx =
        "     1.4            M                                       ANTEX VERSION / SYST\n"
        "                                                            END OF HEADER\n"
        "                                                            START OF ANTENNA\n"
        "TPSCR.G3        TPSH                                        TYPE / SERIAL NO\n"
        "   180.0                                                    DAZI\n"
        "     0.0  90.0  45.0                                        ZEN1 / ZEN2 / DZEN\n"
        "   G01                                                      START OF FREQUENCY\n"
        "      0.72     -0.53     71.43                              NORTH / EAST / UP\n"
        "   NOAZI    0.00   -4.00   -8.00\n"
        "     0.0    0.00   -2.00   -6.00\n"
        "   180.0    0.00   -6.00  -10.00\n"
        "   360.0    0.00   -2.00   -6.00\n"
        "   G01                                                      END OF FREQUENCY\n"
        "                                                            END OF ANTENNA\n";

    const loki::gnss::AntexFile out =
        loki::gnss::AntexParser{}.parse(writeTemp("loki_test_antex_pcv.atx", atx));
    REQUIRE(out.antennas.size() == 1);
    REQUIRE(out.antennas[0].freqs.size() == 1);
    const loki::gnss::PcvPattern& pcv = out.antennas[0].freqs[0].pcv;

    REQUIRE(pcv.pcv.size() == 4);          // NOAZI + 3 azimuth rows
    REQUIRE(pcv.azimuths.size() == 3);
    CHECK_THAT(pcv.dzen, WithinAbs(45.0, 1e-12));
    CHECK_THAT(pcv.dazi, WithinAbs(180.0, 1e-12));
    CHECK_THAT(pcv.pcv[0][2], WithinAbs(-8.0, 1e-12));

    // NOAZI (negative azimuth): linear in zenith, clamped beyond the grid.
    CHECK_THAT(loki::gnss::pcvMm(pcv, 22.5, -1.0), WithinAbs(-2.0, 1e-12));
    CHECK_THAT(loki::gnss::pcvMm(pcv, 95.0, -1.0), WithinAbs(-8.0, 1e-12));
    // Azimuth rows: 90 deg lies halfway between the 0 and 180 deg rows.
    CHECK_THAT(loki::gnss::pcvMm(pcv, 45.0, 0.0),  WithinAbs(-2.0, 1e-12));
    CHECK_THAT(loki::gnss::pcvMm(pcv, 45.0, 90.0), WithinAbs(-4.0, 1e-12));
    CHECK_THAT(loki::gnss::pcvMm(pcv, 67.5, 180.0), WithinAbs(-8.0, 1e-12));
}

TEST_CASE("readGzipText reads plain and compressed files without gzip", "[gnss][gzip]")
{
    using loki::gnss::readGzipText;

    CHECK(readGzipText(writeTemp("loki_test_plain.txt", "one\r\ntwo\n")) == "one\ntwo\n");

    // gzip of "loki\n" (python: gzip.compress(b"loki\n", mtime=0)).
    const std::string gz(
        "\037\213\010\000\000\000\000\000\002\377\313\311\317\316\344\002\000\065\227\315\351\005\000\000\000", 25);
    const auto path = std::filesystem::temp_directory_path() / "loki_test_text.gz";
    {
        std::ofstream f(path, std::ios::binary);
        f.write(gz.data(), static_cast<std::streamsize>(gz.size()));
    }
    CHECK(readGzipText(path.string()) == "loki\n");
    {
        std::ofstream f(path, std::ios::binary);
        f.write(gz.data(), 12);   // cut in the middle of the compressed data
    }
    CHECK_THROWS_AS(readGzipText(path.string()), loki::ParseException);
    CHECK_THROWS_AS(readGzipText("no_such_file.gz"), loki::FileNotFoundException);
}
