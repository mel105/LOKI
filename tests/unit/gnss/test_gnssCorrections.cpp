#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <loki/gnss/correctionModel.hpp>
#include <loki/gnss/gnssUtils.hpp>
#include <loki/gnss/ionosphere.hpp>
#include <loki/gnss/relativity.hpp>
#include <loki/gnss/satVisibility.hpp>
#include <loki/gnss/troposphere.hpp>

#include <array>
#include <cmath>
#include <numbers>

using namespace loki::gnss;
using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinRel;

namespace {

constexpr double DEG = std::numbers::pi / 180.0;
constexpr double C   = 299792458.0;

// GOPE00CZE reference position, ITRF2020 [m].
constexpr std::array<double, 3> GOPE{3979316.439, 1050312.253, 4857066.904};

} // namespace

// -----------------------------------------------------------------------------
//  Troposphere
// -----------------------------------------------------------------------------

TEST_CASE("Saastamoinen ZHD: standard pressure at 45 deg, sea level", "[gnss][tropo]")
{
    // ZHD = 0.0022768 * P / (1 - 0.00266 cos(2 lat) - 0.00028 h_km), cos(90 deg) = 0.
    REQUIRE_THAT(SaastamoinenModel::zhdFromPressure(1013.25, 45.0 * DEG, 0.0),
                 WithinAbs(0.0022768 * 1013.25, 1.0e-6));
}

TEST_CASE("Saastamoinen ZHD decreases with height", "[gnss][tropo]")
{
    const double z0   = SaastamoinenModel::zhd(50.0 * DEG, 0.0);
    const double z600 = SaastamoinenModel::zhd(50.0 * DEG, 600.0);
    REQUIRE(z0 > 2.25);
    REQUIRE(z0 < 2.35);
    REQUIRE(z600 < z0);
    REQUIRE(SaastamoinenModel::zwd(0.0) > 0.05);
    REQUIRE(SaastamoinenModel::zwd(0.0) < 0.3);
}

TEST_CASE("Saastamoinen slant delay grows toward the horizon", "[gnss][tropo]")
{
    SaastamoinenModel m;
    CorrectionInput in;
    in.lat = 49.9 * DEG;
    in.h   = 590.0;
    in.elevation = 90.0 * DEG;
    const double zenith = m.delay(in);
    in.elevation = 30.0 * DEG;
    const double el30 = m.delay(in);
    in.elevation = 10.0 * DEG;
    const double el10 = m.delay(in);
    REQUIRE(zenith > 2.0);
    REQUIRE(el30 > 1.9 * zenith);
    REQUIRE(el10 > el30);
}

TEST_CASE("Niell mapping functions: 1 at zenith, about 1/sin(el) above 30 deg", "[gnss][tropo]")
{
    const double lat = 49.9 * DEG;
    REQUIRE_THAT(NiellMappingFunction::wet(lat, 90.0 * DEG), WithinAbs(1.0, 1.0e-3));
    REQUIRE_THAT(NiellMappingFunction::hydrostatic(lat, 0.0, 75, 90.0 * DEG),
                 WithinAbs(1.0, 1.0e-3));
    const double m30 = NiellMappingFunction::wet(lat, 30.0 * DEG);
    REQUIRE_THAT(m30, WithinRel(2.0, 0.01));
    REQUIRE(NiellMappingFunction::wet(lat, 5.0 * DEG) > 9.0);
}

TEST_CASE("IwvConverter: Bevis conversion factor and IWV", "[gnss][tropo][iwv]")
{
    // Bevis et al. (1994): pi ~ 0.15 for T_m ~ 270 K.
    // k2' = 0.221 K/Pa, k3 = 3776 K^2/Pa, R_v = 461.522 J/(kg K), rho_w = 1000 kg/m^3.
    const double tm = 270.0;
    const double expectedPi = 1.0e6 / (1000.0 * 461.522 * (3776.0 / tm + 0.221));
    REQUIRE_THAT(IwvConverter::conversionFactor(tm), WithinRel(expectedPi, 1.0e-12));
    REQUIRE(IwvConverter::conversionFactor(tm) > 0.14);
    REQUIRE(IwvConverter::conversionFactor(tm) < 0.17);

    // ZWD 0.10 m -> about 15 kg/m^2 (= 15 mm precipitable water).
    REQUIRE_THAT(IwvConverter::zwdToIwv(0.10, tm), WithinRel(expectedPi * 100.0, 1.0e-12));

    REQUIRE_THAT(IwvConverter::surfaceTempToMeanTemp(288.15),
                 WithinAbs(70.2 + 0.72 * 288.15, 1.0e-12));
}

// -----------------------------------------------------------------------------
//  Ionosphere
// -----------------------------------------------------------------------------

TEST_CASE("Klobuchar: zero coefficients give the 5 ns night-time delay", "[gnss][iono]")
{
    const KlobucharModel m({0.0, 0.0, 0.0, 0.0}, {0.0, 0.0, 0.0, 0.0});
    CorrectionInput in;
    in.lat = 49.9 * DEG;
    in.lon = 14.8 * DEG;
    in.elevation = 90.0 * DEG;
    in.gpsSow = 43200.0;
    // F = 1 + 16 * (0.53 - 0.5)^3 at zenith.
    const double f = 1.0 + 16.0 * std::pow(0.03, 3.0);
    REQUIRE_THAT(m.delay(in), WithinRel(5.0e-9 * f * C, 1.0e-9));
}

TEST_CASE("Klobuchar: daytime peak exceeds night and low elevation exceeds zenith", "[gnss][iono]")
{
    // Typical broadcast coefficients (order of magnitude of GPS LNAV values).
    const KlobucharModel m({1.1176e-8, 7.4506e-9, -5.9605e-8, -5.9605e-8},
                           {9.0112e4, 4.9152e4, -1.3107e5, -3.2768e5});
    CorrectionInput in;
    in.lat = 49.9 * DEG;
    in.lon = 14.8 * DEG;
    in.elevation = 90.0 * DEG;

    // Local time 14:00 at the pierce point gives the maximum.
    in.gpsSow = 50400.0 - 4.32e4 * (in.lon / std::numbers::pi);
    const double day = m.delay(in);
    in.gpsSow += 43200.0;
    const double night = m.delay(in);
    REQUIRE(day > night);

    in.gpsSow = 50400.0 - 4.32e4 * (in.lon / std::numbers::pi);
    // Obliquity factor at 15 deg is ~2.5, but the pierce point moves away
    // from the 14:00 maximum, so only a clearly larger delay is required.
    in.elevation = 15.0 * DEG;
    REQUIRE(m.delay(in) > 1.5 * day);
}

// -----------------------------------------------------------------------------
//  Relativity (Sagnac) and geometry helpers
// -----------------------------------------------------------------------------

TEST_CASE("Sagnac delay formula and sign", "[gnss][sagnac]")
{
    const std::array<double, 3> sat{26.0e6, 0.0, 0.0};
    const std::array<double, 3> rcv{0.0, 6.4e6, 0.0};
    const double expected = Relativity::OMEGA_E / C * (26.0e6 * 6.4e6);
    REQUIRE_THAT(Relativity::sagnacDelay(sat, rcv), WithinRel(expected, 1.0e-12));
    // Swapping the geometry flips the sign.
    REQUIRE_THAT(Relativity::sagnacDelay(rcv, sat), WithinRel(-expected, 1.0e-12));
}

TEST_CASE("rotateSatPosition preserves radius and rotates about Z", "[gnss][sagnac]")
{
    const std::array<double, 3> sat{15.0e6, 20.0e6, 5.0e6};
    constexpr double TOF = 0.075;   // ~ signal travel time [s]
    const auto r = Relativity::rotateSatPosition(sat, TOF);
    const double n0 = std::hypot(sat[0], sat[1], sat[2]);
    const double n1 = std::hypot(r[0], r[1], r[2]);
    REQUIRE_THAT(n1, WithinAbs(n0, 1.0e-6));
    REQUIRE_THAT(r[2], WithinAbs(sat[2], 1.0e-9));
    // Rotation angle omega * tof.
    const double ang = std::atan2(sat[1], sat[0]) - std::atan2(r[1], r[0]);
    REQUIRE_THAT(std::abs(ang), WithinRel(Relativity::OMEGA_E * TOF, 1.0e-6));
}

TEST_CASE("ecefToElevAzim: satellite on the local vertical has 90 deg elevation", "[gnss][geometry]")
{
    const double n = std::hypot(GOPE[0], GOPE[1], GOPE[2]);
    // Along the geocentric radius: elevation slightly below 90 deg because
    // the geodetic vertical differs from the geocentric one (~0.19 deg here).
    const std::array<double, 3> sat{GOPE[0] / n * 26.0e6, GOPE[1] / n * 26.0e6, GOPE[2] / n * 26.0e6};
    double el = 0.0;
    double az = 0.0;
    SatVisibility::ecefToElevAzim(sat, GOPE, el, az);
    REQUIRE(el > 89.5);
    REQUIRE(el <= 90.0);
}

TEST_CASE("ecefToElevAzim: satellite below the horizon has negative elevation", "[gnss][geometry]")
{
    const std::array<double, 3> opposite{-GOPE[0], -GOPE[1], -GOPE[2]};
    double el = 0.0;
    double az = 0.0;
    SatVisibility::ecefToElevAzim(opposite, GOPE, el, az);
    REQUIRE_THAT(el, WithinAbs(-90.0, 0.5));
}

TEST_CASE("elevationWeight is sin^2(el)", "[gnss][utils]")
{
    REQUIRE_THAT(elevationWeight(90.0 * DEG), WithinAbs(1.0,  1.0e-12));
    REQUIRE_THAT(elevationWeight(30.0 * DEG), WithinAbs(0.25, 1.0e-12));
}
