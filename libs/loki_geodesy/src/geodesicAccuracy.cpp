#include <loki/geodesy/geodesicAccuracy.hpp>

#include <loki/core/exceptions.hpp>

#include <cmath>
#include <numbers>

using namespace loki;
using namespace loki::math;

namespace loki::geodesy {

namespace {

constexpr double DEG2RAD            = std::numbers::pi / 180.0;
constexpr double MIN_REDUCED_LENGTH = 1.0e-6;     // [m]
constexpr double MIN_COS_LAT        = 1.0e-9;     // 6 mm from the pole

/// Unit vectors (north, east) along a line and to the right of it.
struct Directions {
    Eigen::RowVector2d along;
    Eigen::RowVector2d right;
};

Directions directions(double azimuthDeg)
{
    const double a = azimuthDeg * DEG2RAD;
    return {{std::cos(a), std::sin(a)}, {-std::sin(a), std::cos(a)}};
}

/// Turn of a transported direction from the meridian for 1 m to the east [rad/m].
double convergence(double latDeg, const Ellipsoid& ell)
{
    const double lat = latDeg * DEG2RAD;
    if (std::cos(lat) < MIN_COS_LAT) {
        throw DataException("The accuracy of an azimuth cannot be computed at a pole.");
    }
    return std::tan(lat) / ell.N(lat);
}

} // namespace

InverseJacobian inverseJacobian(const GeodesicResult& line, double lat1Deg, double lat2Deg,
                                const Ellipsoid& ell)
{
    const GeodesicScales& s = line.scales;
    if (std::abs(s.reducedLength) < MIN_REDUCED_LENGTH) {
        throw DataException("The accuracy of a line cannot be computed: its points are identical "
                            "or exactly opposite on the Earth.");
    }
    const Directions start = directions(line.azimuthFwd);
    const Directions end   = directions(line.azimuthRev - 180.0);    // direction of travel

    InverseJacobian j;
    j.row(0) << -start.along, end.along;
    j.row(1) << -s.scale12 / s.reducedLength * start.right, end.right / s.reducedLength;
    j.row(2) << -start.right / s.reducedLength, s.scale21 / s.reducedLength * end.right;
    j(1, 1) += convergence(lat1Deg, ell);
    j(2, 3) += convergence(lat2Deg, ell);
    return j;
}

DirectJacobian directJacobian(const DirectResult& line, double lat1Deg, double azimuthDeg,
                              const Ellipsoid& ell)
{
    const GeodesicScales& s     = line.scales;
    const Directions      start = directions(azimuthDeg);
    const Directions      end   = directions(line.azimuthRev - 180.0);

    // Moves of the end along the line and to the right of it.
    Eigen::RowVector4d along, right;
    along << start.along, 0.0, 1.0;
    right << s.scale12 * start.right, s.reducedLength, 0.0;
    right(1) -= s.reducedLength * convergence(lat1Deg, ell);
    return end.along.transpose() * along + end.right.transpose() * right;
}

} // namespace loki::geodesy
