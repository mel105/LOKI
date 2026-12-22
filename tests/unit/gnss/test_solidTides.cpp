#include <catch2/catch_test_macros.hpp>

#include "loki/gnss/solidTides.hpp"

#include <cmath>

// =============================================================================
// test_solidTides.cpp
//
// Sanity checks for SolidTidesModel::displacement() (IERS 2010 step-1):
//   - the displacement magnitude stays within the physical range of the
//     degree-2 solid tide (< 0.5 m),
//   - the radial component changes over half a day (semi-diurnal signal).
// =============================================================================

namespace {

double radial(const std::array<double, 3>& sta, const std::array<double, 3>& d)
{
    const double r = std::sqrt(sta[0]*sta[0] + sta[1]*sta[1] + sta[2]*sta[2]);
    return (d[0]*sta[0] + d[1]*sta[1] + d[2]*sta[2]) / r;
}

} // namespace

TEST_CASE("Solid tide displacement has physical magnitude", "[gnss][tides]")
{
    // WTZR, 2024-03-15 (GPS week 2305, day 5).
    const std::array<double, 3> sta{4075580.241, 931854.126, 4801568.321};
    constexpr int    WEEK    = 2305;
    constexpr double DAY_SOW = 5.0 * 86400.0;
    constexpr double MAX_DISPLACEMENT_M = 0.5;
    constexpr double MIN_RADIAL_RANGE_M = 0.05;

    double rMin = 1.0e9, rMax = -1.0e9;
    for (int h = 0; h < 24; ++h) {
        const auto d = loki::gnss::SolidTidesModel::displacement(
            sta, WEEK, DAY_SOW + 3600.0 * h);
        const double n = std::sqrt(d[0]*d[0] + d[1]*d[1] + d[2]*d[2]);
        CHECK(n < MAX_DISPLACEMENT_M);
        const double r = radial(sta, d);
        rMin = std::min(rMin, r);
        rMax = std::max(rMax, r);
    }
    CHECK(rMax - rMin > MIN_RADIAL_RANGE_M);
}
