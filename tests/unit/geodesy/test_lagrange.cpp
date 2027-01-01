#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <loki/core/exceptions.hpp>
#include <loki/geodesy/lagrangeOrbit.hpp>

#include <algorithm>
#include <cmath>
#include <memory>
#include <numbers>
#include <optional>

using namespace loki;
using namespace loki::geodesy;
using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinRel;

namespace {

constexpr double DEG = std::numbers::pi / 180.0;
constexpr double DAY = 86400.0;

OrbitElements elements(double aKm, double e, double i, double node, double perigee, double anomaly)
{
    return {aKm * 1000.0, e, i * DEG, node * DEG, perigee * DEG, anomaly * DEG};
}

/// Largest differences of the mean elements of Lagrange and of the numerical orbit [m].
struct Differences {
    double                        axis{0.0}, shape{0.0}, plane{0.0};
    std::optional<OrbitResonance> resonance;
    ElementRates                  total;
};

Differences compare(const OrbitElements& start, const OrbitForces& forces, double days, int samples)
{
    const SkyTime first(CalendarTime{2027, 6, 21, 0, 0, 0.0}, TimeScale::UTC);
    const SkyTime last  = first.plusSeconds(days * DAY);
    const auto    earth = std::make_shared<const EarthOrientation>(first, last);
    const auto    state = stateFromElements(start);
    const NumericalOrbit numerical(first, state, forces, earth, first, last);
    const LagrangeOrbit  lagrange(first, state, forces, earth, last);
    const auto shape  = [](const OrbitElements& e) {
        return Eigen::Vector2d(e.eccentricity * std::cos(e.perigee + e.node), e.eccentricity * std::sin(e.perigee + e.node));
    };
    const auto normal = [](const OrbitElements& e) {
        return Eigen::Vector3d(std::sin(e.inclination) * std::sin(e.node), -std::sin(e.inclination) * std::cos(e.node),
                               std::cos(e.inclination));
    };
    Differences d;
    d.resonance = lagrange.resonance();
    d.total     = lagrange.total();
    for (int i = 0; i <= samples; ++i) {
        const SkyTime       t = first.plusSeconds(days * DAY * i / samples);
        const OrbitElements a = lagrange.mean(t), b = lagrange.meanOf(t, numerical.at(t));
        d.axis  = std::max(d.axis, std::abs(a.semiMajorAxis - b.semiMajorAxis));
        d.shape = std::max(d.shape, a.semiMajorAxis * (shape(a) - shape(b)).norm());
        d.plane = std::max(d.plane, a.semiMajorAxis * (normal(a) - normal(b)).norm());
    }
    return d;
}

} // namespace

TEST_CASE("Lagrange: the flattening turns the node and the perigee as in the textbooks", "[lagrange]")
{
    for (const OrbitElements& e : {elements(7078, 0.0012, 98.19, 185, 90, 0), elements(26554, 0.72, 63.4, 250, 270, 0),
                                   elements(12000, 0.3, 28.0, 10, 200, 77)}) {
        const ElementRates    r = zonalRates(e, 2);
        const OrbitPrecession known = flatteningPrecession(e);
        const double          n = meanMotion(e), p = e.semiMajorAxis * (1.0 - e.eccentricity * e.eccentricity);
        constexpr double      J2 = 1.0826355e-3, RADIUS = 6378136.3;
        const double          c = std::cos(e.inclination);
        const double anomaly = 0.75 * n * J2 * std::pow(RADIUS / p, 2) * std::sqrt(1.0 - e.eccentricity * e.eccentricity) * (3.0 * c * c - 1.0);
        CHECK_THAT(r.node, WithinRel(known.nodeRate, 1e-6));
        CHECK_THAT(r.perigee, WithinAbs(known.perigeeRate, 1e-6 * std::abs(known.nodeRate)));
        CHECK_THAT(r.meanAnomaly, WithinRel(anomaly, 1e-5));
        CHECK_THAT(r.semiMajorAxis * DAY, WithinAbs(0.0, 1e-6));
        CHECK_THAT(r.eccentricity * DAY, WithinAbs(0.0, 1e-12));
        CHECK_THAT(r.inclination * DAY, WithinAbs(0.0, 1e-12));
    }
}

TEST_CASE("Lagrange: the term J3 changes the eccentricity", "[lagrange]")
{
    const OrbitElements e = elements(12000, 0.3, 28.0, 10, 200, 77);
    const double        s = std::sin(e.inclination), p = e.semiMajorAxis * (1.0 - e.eccentricity * e.eccentricity);
    constexpr double    J3 = -2.5324e-6, RADIUS = 6378136.3;
    // Kaula 1966: -3/2 n J3 (R/p)^3 (1 - e^2) sin i (5/4 sin^2 i - 1) cos w
    const double expected = 1.5 * meanMotion(e) * J3 * std::pow(RADIUS / p, 3) * (1.0 - e.eccentricity * e.eccentricity)
                            * s * (1.25 * s * s - 1.0) * std::cos(e.perigee);
    CHECK_THAT(std::abs(zonalRates(e, 3).eccentricity), WithinRel(std::abs(expected), 1e-4));
}

TEST_CASE("Lagrange: mean elements agree with the numerical orbit", "[lagrange]")
{
    SECTION("low satellite, all the gravity terms")
    {
        const Differences d = compare(elements(7078, 0.0012, 98.19, 185, 90, 0), {4, true, true, true, true, 0.0}, 2.0, 7);
        CHECK(d.axis < 30.0);
        CHECK(d.shape < 30.0);
        CHECK(d.plane < 15.0);
        CHECK_FALSE(d.resonance.has_value());
        CHECK_THAT(d.total.node * DAY / DEG, WithinAbs(0.981, 0.002));
    }
    SECTION("navigation satellite in the resonance 2 : 1")
    {
        const Differences d = compare(elements(26560, 0.008, 55, 40, 30, 10), {4, true, true, true, true, 0.0}, 15.0, 6);
        CHECK(d.axis < 10.0);
        CHECK(d.shape < 25.0);
        CHECK(d.plane < 10.0);
        REQUIRE(d.resonance.has_value());
        CHECK(d.resonance->revolutions == 2);
        CHECK(d.resonance->days == 1);
        CHECK(std::abs(d.total.semiMajorAxis * DAY) > 1.0);     // metres a day, only by the resonance
    }
    SECTION("geostationary satellite with the sunlight")
    {
        const Differences d = compare(elements(42164.17, 0.0002, 0.05, 80, 0, 203), {3, true, true, true, true, 0.02}, 10.0, 6);
        CHECK(d.axis < 80.0);
        CHECK(d.shape < 200.0);
        CHECK(d.plane < 40.0);
        REQUIRE(d.resonance.has_value());
        CHECK(d.resonance->revolutions == 1);
        CHECK(d.total.semiMajorAxis * DAY < -50.0);
    }
}

TEST_CASE("Lagrange: an orbit without forces does not change", "[lagrange]")
{
    const OrbitElements start = elements(8000, 0.1, 50, 30, 20, 10);
    const SkyTime       first(CalendarTime{2027, 6, 21, 0, 0, 0.0}, TimeScale::UTC);
    const SkyTime       last  = first.plusSeconds(DAY);
    const auto          earth = std::make_shared<const EarthOrientation>(first, last);
    const LagrangeOrbit orbit(first, stateFromElements(start), {0, false, false, false, false, 0.0}, earth, last);
    const OrbitElements known = movedAlong(start, DAY), e = orbit.mean(last);
    CHECK(orbit.forces().empty());
    CHECK_THAT(e.semiMajorAxis, WithinAbs(known.semiMajorAxis, 1e-4));
    CHECK_THAT(e.eccentricity, WithinAbs(known.eccentricity, 1e-10));
    CHECK_THAT(e.node, WithinAbs(known.node, 1e-10));
    CHECK_THAT(std::remainder(e.meanAnomaly - known.meanAnomaly, 2.0 * std::numbers::pi), WithinAbs(0.0, 1e-8));
    CHECK_THROWS_AS(orbit.mean(last.plusSeconds(10.0)), DataException);
}

TEST_CASE("Lagrange: wrong orbits are refused", "[lagrange]")
{
    const SkyTime first(CalendarTime{2027, 6, 21, 0, 0, 0.0}, TimeScale::UTC);
    const auto    earth = std::make_shared<const EarthOrientation>(first, first.plusSeconds(DAY));
    const OrbitForces j2{2, true, false, false, false, 0.0};
    CHECK_THROWS_AS(LagrangeOrbit(first, stateFromElements(elements(8000, 0.01, 179.5, 0, 0, 0)), j2, earth, first), DataException);
    CHECK_THROWS_AS(LagrangeOrbit(first, stateFromElements(elements(8000, 0.01, 50, 0, 0, 0)), j2, earth, first.plusSeconds(-10.0)),
                    DataException);
    CHECK_THROWS_AS(GravityField(4, true, true, -1), DataException);
}

TEST_CASE("Lagrange: special orbits", "[lagrange]")
{
    CHECK_THAT(criticalInclination() / DEG, WithinAbs(63.4349, 1e-4));
    OrbitElements critical = elements(26554, 0.72, 0.0, 250, 270, 0);
    critical.inclination   = criticalInclination();
    CHECK_THAT(zonalRates(critical, 2).perigee * DAY / DEG, WithinAbs(0.0, 1e-9));

    // Landsat 8: Sun-synchronous, 98.2 deg, 233 revolutions in 16 days, 705 km over the equator.
    OrbitElements              landsat = elements(7077.7, 0.001, 98.2, 0, 90, 0);
    const std::optional<double> tilt   = sunSynchronousInclination(landsat, 8);
    REQUIRE(tilt.has_value());
    CHECK_THAT(*tilt / DEG, WithinAbs(98.2, 0.05));
    landsat.inclination     = *tilt;
    const TrackRepetition t = trackRepetition(landsat, zonalRates(landsat, 8), 16);
    CHECK(t.cycle.revolutions == 233);
    CHECK(t.cycle.days == 16);
    CHECK_THAT(t.period / DAY, WithinAbs(16.0, 0.001));
    landsat.semiMajorAxis += t.correction;
    CHECK(std::abs(trackRepetition(landsat, zonalRates(landsat, 8), 16).shift) < 0.02 * std::abs(t.shift) + 1.0);

    CHECK_FALSE(sunSynchronousInclination(elements(26560, 0.01, 55, 0, 0, 0), 4).has_value());
    CHECK_THROWS_AS(trackRepetition(landsat, {}, 0), DataException);
}
