#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <loki/gnss/broadcastOrbit.hpp>
#include <loki/gnss/correctionModel.hpp>
#include <loki/gnss/gnssProductCatalog.hpp>
#include <loki/gnss/gnssUtils.hpp>
#include <loki/gnss/ionexFile.hpp>
#include <loki/gnss/ionosphere.hpp>
#include <loki/gnss/relativity.hpp>
#include <loki/gnss/rinexNavParser.hpp>
#include <loki/gnss/rinexObsParser.hpp>
#include <loki/gnss/satVisibility.hpp>
#include <loki/gnss/sppSolver.hpp>
#include <loki/gnss/troposphere.hpp>

#include <array>
#include <cmath>
#include <limits>
#include <memory>
#include <numbers>
#include <string>
#include <vector>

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

TEST_CASE("Klobuchar: the delay grows with 1/f^2", "[gnss][iono]")
{
    const KlobucharModel m({0.0, 0.0, 0.0, 0.0}, {0.0, 0.0, 0.0, 0.0});
    CorrectionInput in;
    in.elevation    = 90.0 * DEG;
    const double l1 = m.delay(in);
    in.frequencyHz  = 1176.45e6;
    REQUIRE_THAT(m.delay(in), WithinRel(l1 * std::pow(154.0 / 115.0, 2), 1.0e-9));
}

namespace {

/// Two maps with the same TEC everywhere between 45 and 60 deg of latitude.
IonexFile constantMaps(double tecu, const std::string& mapping)
{
    IonexFile f;
    f.mappingFunction = mapping;
    for (const double hour : {0.0, 12.0}) {
        TecMap m;
        m.time      = {2300, hour * 3600.0};
        m.lats = {60.0, 55.0, 50.0, 45.0};
        for (double lon = -180.0; lon <= 180.0; lon += 10.0) m.lons.push_back(lon);
        m.tec.assign(m.lats.size(), std::vector<double>(m.lons.size(), tecu));
        f.tecMaps.push_back(std::move(m));
    }
    return f;
}

CorrectionInput overGope(double elevationDeg, double azimuthDeg)
{
    CorrectionInput in;
    in.lat       = 49.9 * DEG;
    in.lon       = 14.8 * DEG;
    in.elevation = elevationDeg * DEG;
    in.azimuth   = azimuthDeg * DEG;
    in.gpsWeek   = 2300;
    in.gpsSow    = 6.0 * 3600.0;
    in.staX      = GOPE[0];
    in.staY      = GOPE[1];
    in.staZ      = GOPE[2];
    return in;
}

} // namespace

TEST_CASE("IONEX maps: delay of 10 TECU on two frequencies and two mapping functions", "[gnss][iono]")
{
    const IonexModel modified(constantMaps(10.0, "MSLM"));
    auto             in = overGope(90.0, 0.0);
    CHECK_THAT(modified.delay(in), WithinAbs(1.6240, 1.0e-4));          // 0.1624 m for 1 TECU on L1
    in.frequencyHz = 1176.45e6;
    CHECK_THAT(modified.delay(in), WithinAbs(2.9124, 1.0e-4));
    in             = overGope(30.0, 90.0);
    const double z = 60.0 * DEG;
    CHECK_THAT(modified.delay(in) / 1.6240,
               WithinAbs(1.0 / std::sqrt(1.0 - std::pow(6371.0 / 6877.7 * std::sin(0.9782 * z), 2)), 1.0e-3));
    CHECK_THAT(IonexModel(constantMaps(10.0, "COSZ")).delay(in) / 1.6240,
               WithinAbs(1.0 / std::sqrt(1.0 - std::pow(6371.0 / 6821.0 * std::sin(z), 2)), 1.0e-3));
    CHECK(modified.mapPercent() == 100.0);
}

TEST_CASE("IONEX maps: outside their area the other model is scaled to them", "[gnss][iono]")
{
    const auto       klobuchar = [] { return std::make_unique<KlobucharModel>(std::array<double, 4>{}, std::array<double, 4>{}); };
    const IonexModel m(constantMaps(10.0, "MSLM"), klobuchar());
    auto             in = overGope(8.0, 180.0);                         // crosses the layer at 37 deg
    // The model of zero coefficients is 5 ns times its own mapping, the maps over the station give 1.624 m.
    const double shape = (1.0 + 16.0 * std::pow(0.53 - 8.0 / 180.0, 3)) / (1.0 + 16.0 * std::pow(0.03, 3));
    CHECK_THAT(m.delay(in), WithinAbs(1.6240 * shape, 1.0e-3));
    CHECK(m.mapPercent() == 0.0);
    CHECK(std::isnan(IonexModel(constantMaps(10.0, "MSLM")).delay(in)));

    in.gpsSow = 13.0 * 3600.0;                                          // after the last map
    CHECK_THAT(m.delay(in), WithinAbs(klobuchar()->delay(in), 1.0e-9));
}

TEST_CASE("SPP: maps of the ionosphere remove the error of the height", "[gnss][iono][spp]")
{
    const std::string input = LOKI_SAMPLES_INPUT;
    const NavFile     nav   = RinexNavParser{}.parseGz(input + "gnss_iono_nav.rnx");
    const ObsFile     obs   = RinexObsParser{}.parseGz(input + "gnss_iono.rnx");
    const auto&       r     = obs.receiver;
    const double      size  = std::hypot(r.approxX, r.approxY, r.approxZ);

    // Mean error of the height against the true position, which is in the header.
    const auto height = [&](bool maps) {
        std::vector<std::unique_ptr<CorrectionModel>> models;
        models.push_back(std::make_unique<SaastamoinenModel>());
        if (maps) models.push_back(std::make_unique<IonexModel>(readIonex(input + "gnss_iono.inx")));
        SppSolverConfig cfg;
        cfg.constellations = {"GPS", "GALILEO"};
        cfg.sagnac         = true;
        const SppSolver solver(cfg, std::make_unique<BroadcastOrbit>(), std::move(models));
        double          sum = 0.0;
        int             n   = 0;
        for (std::size_t i = 0; i < obs.epochs.size(); i += 10) {
            const auto p = solver.solve(obs.epochs[i], nav, {r.approxX, r.approxY, r.approxZ});
            REQUIRE(p.valid);
            sum += ((p.x - r.approxX) * r.approxX + (p.y - r.approxY) * r.approxY + (p.z - r.approxZ) * r.approxZ) / size;
            ++n;
        }
        return sum / n;
    };
    const double without = height(false), with = height(true);
    CAPTURE(without, with);
    CHECK(without > 5.0);
    CHECK(std::fabs(with) < 1.5);
}

TEST_CASE("The code on the first frequency goes first", "[gnss]")
{
    SatObs s;
    s.obs["C5X"].value = 2.4e7;
    s.obs["C5X"].valid = true;
    CHECK(chooseCode(s, GnssSystem::GALILEO).code == "C5X");
    s.obs["C1C"].value = 2.3e7;
    s.obs["C1C"].valid = true;
    CHECK(chooseCode(s, GnssSystem::GALILEO).code == "C1C");
    CHECK(selectPseudorange(s, GnssSystem::GALILEO) == 2.3e7);
    CHECK(chooseCode(SatObs{}, GnssSystem::GPS).rangeM == 0.0);
}

TEST_CASE("Maps of the ionosphere are needed only for SPP with maps", "[gnss][iono]")
{
    loki::GnssConfig cfg;
    cfg.corrections.ionosphere = "ionex";
    CHECK_FALSE(needsIonexMaps(cfg));
    cfg.spp.enabled = true;
    CHECK(needsIonexMaps(cfg));
    cfg.corrections.ionexFiles = {"own.inx"};
    CHECK_FALSE(needsIonexMaps(cfg));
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
