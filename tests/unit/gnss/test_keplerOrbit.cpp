#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <loki/gnss/gnssTypes.hpp>
#include <loki/gnss/keplerOrbit.hpp>

#include <cmath>
#include <numbers>

using namespace loki::gnss;
using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinRel;

namespace {

constexpr double GM = 3.986004418e14;           // WGS84 [m^3/s^2]
constexpr double OMEGA_E = 7.2921151467e-5;     // [rad/s]
constexpr double SQRT_A = 5153.7955;            // GPS-like semi-major axis ^ 0.5
constexpr int    WEEK = 2305;
constexpr double TOE = 302400.0;                // [s of week]

// Circular orbit without harmonic corrections.
GpsBroadcastEph circularEph()
{
    GpsBroadcastEph e;
    e.prn    = 1;
    e.toe    = GpsTime{WEEK, TOE};
    e.toc    = GpsTime{WEEK, TOE};
    e.week   = WEEK;
    e.sqrtA  = SQRT_A;
    e.e      = 0.0;
    e.i0     = 55.0 * std::numbers::pi / 180.0;
    e.Omega0 = 1.0;
    e.omega  = 0.0;
    e.M0     = 0.3;
    e.af0    = 1.0e-4;
    e.af1    = 1.0e-11;
    e.TGD    = 5.0e-9;
    return e;
}

} // namespace

TEST_CASE("KeplerOrbit: circular orbit radius equals the semi-major axis", "[gnss][kepler]")
{
    const auto eph = circularEph();
    const double a = SQRT_A * SQRT_A;
    for (double dt : {0.0, 900.0, 3600.0, -5400.0}) {
        const auto s = KeplerOrbit::computeGps(eph, GpsTime{WEEK, TOE + dt});
        INFO("dt=" << dt);
        REQUIRE(s.valid);
        REQUIRE_THAT(std::hypot(s.x, s.y, s.z), WithinRel(a, 1.0e-9));
    }
}

TEST_CASE("KeplerOrbit: after one orbital period only Earth rotation remains", "[gnss][kepler]")
{
    const auto eph = circularEph();
    const double a = SQRT_A * SQRT_A;
    const double period = 2.0 * std::numbers::pi * std::sqrt(a * a * a / GM);
    const auto s0 = KeplerOrbit::computeGps(eph, GpsTime{WEEK, TOE});
    const auto s1 = KeplerOrbit::computeGps(eph, GpsTime{WEEK, TOE + period});

    // Same inertial position; ECEF frame rotated by omega_e * period about Z.
    REQUIRE_THAT(s1.z, WithinAbs(s0.z, 1.0e-3));
    const double rot = OMEGA_E * period;
    const double xr =  std::cos(rot) * s0.x + std::sin(rot) * s0.y;
    const double yr = -std::sin(rot) * s0.x + std::cos(rot) * s0.y;
    REQUIRE_THAT(s1.x, WithinAbs(xr, 1.0e-3));
    REQUIRE_THAT(s1.y, WithinAbs(yr, 1.0e-3));
}

TEST_CASE("KeplerOrbit: clock bias = af0 + af1 dt - TGD for a circular orbit", "[gnss][kepler]")
{
    // e = 0 -> relativistic term F * e * sqrtA * sin(E) vanishes.
    const auto eph = circularEph();
    constexpr double DT = 1800.0;
    const auto s = KeplerOrbit::computeGps(eph, GpsTime{WEEK, TOE + DT});
    REQUIRE_THAT(s.clkBias, WithinAbs(eph.af0 + eph.af1 * DT - eph.TGD, 1.0e-15));
}

TEST_CASE("KeplerOrbit: inclination bounds the Z coordinate", "[gnss][kepler]")
{
    const auto eph = circularEph();
    const double zMax = SQRT_A * SQRT_A * std::sin(eph.i0);
    for (double dt = 0.0; dt < 43200.0; dt += 600.0) {
        const auto s = KeplerOrbit::computeGps(eph, GpsTime{WEEK, TOE + dt});
        REQUIRE(std::abs(s.z) <= zMax * (1.0 + 1.0e-12));
    }
}
