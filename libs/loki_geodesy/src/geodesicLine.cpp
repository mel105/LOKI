#include <loki/geodesy/geodesicLine.hpp>

#include <loki/core/exceptions.hpp>

#include <geodesic.h>

#include <cmath>
#include <limits>

using namespace loki;
using namespace loki::math;

namespace loki::geodesy {

namespace {

constexpr double MEAN_RADIUS = 6371008.8;    // IUGG arithmetic mean radius [m]
constexpr double HALF_CIRCLE = 180.0;
constexpr double FULL_CIRCLE = 360.0;

geod_geodesic geodesicOn(const Ellipsoid& ell) noexcept
{
    geod_geodesic g{};
    geod_init(&g, ell.a, ell.f);
    return g;
}

/// Azimuth in [0, 360).
double normalised(double azimuthDeg) noexcept
{
    const double a = std::fmod(azimuthDeg, FULL_CIRCLE);
    const double r = a < 0.0 ? a + FULL_CIRCLE : a;
    return r < FULL_CIRCLE ? r + 0.0 : 0.0;      // -1e-20 + 360 = 360; + 0.0 removes -0
}

void requirePoint(double lat, double lon)
{
    if (!(std::abs(lat) <= FULL_CIRCLE / 4.0) || !std::isfinite(lon)) {
        throw DataException("Geodesic: latitude " + std::to_string(lat) + ", longitude "
                            + std::to_string(lon) + " deg is not a point on the Earth.");
    }
}

} // namespace

GeodesicResult geodesicInverse(double lat1Deg, double lon1Deg, double lat2Deg, double lon2Deg,
                               const Ellipsoid& ell)
{
    requirePoint(lat1Deg, lon1Deg);
    requirePoint(lat2Deg, lon2Deg);
    const geod_geodesic g = geodesicOn(ell);
    double distance{}, azimuth1{}, azimuth2{};
    GeodesicScales scales;
    geod_geninverse(&g, lat1Deg, lon1Deg, lat2Deg, lon2Deg, &distance, &azimuth1, &azimuth2,
                    &scales.reducedLength, &scales.scale12, &scales.scale21, nullptr);
    // The library gives the direction of travel at the end point.
    return {distance, normalised(azimuth1), normalised(azimuth2 + HALF_CIRCLE), scales};
}

DirectResult geodesicDirect(double lat1Deg, double lon1Deg, double azimuthDeg, double distance,
                            const Ellipsoid& ell)
{
    requirePoint(lat1Deg, lon1Deg);
    if (!std::isfinite(azimuthDeg) || !std::isfinite(distance)) {
        throw DataException("Geodesic: the azimuth and the distance must be finite numbers.");
    }
    const geod_geodesic g = geodesicOn(ell);
    double lat2{}, lon2{}, azimuth2{};
    GeodesicScales scales;
    geod_gendirect(&g, lat1Deg, lon1Deg, azimuthDeg, GEOD_NOFLAGS, distance, &lat2, &lon2,
                   &azimuth2, nullptr, &scales.reducedLength, &scales.scale12, &scales.scale21,
                   nullptr);
    return {lat2, lon2, normalised(azimuth2 + HALF_CIRCLE), scales};
}

Ellipsoid meanSphere()
{
    return Ellipsoid(MEAN_RADIUS, std::numeric_limits<double>::infinity());
}

} // namespace loki::geodesy
