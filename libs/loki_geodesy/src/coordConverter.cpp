#include <loki/geodesy/coordConverter.hpp>

#include <cmath>
#include <numbers>

using namespace loki::math;

namespace loki::geodesy {

namespace {

constexpr double DEG2RAD = std::numbers::pi / 180.0;

} // namespace

std::string systemName(InputCoordSystem system)
{
    switch (system) {
        case InputCoordSystem::ECEF:   return "ECEF";
        case InputCoordSystem::GEOD:   return "GEOD";
        case InputCoordSystem::SPHERE: return "SPHERE";
        case InputCoordSystem::ENU:    return "ENU";
    }
    return "UNKNOWN";
}

CoordConverter::CoordConverter(InputCoordSystem input, InputCoordSystem output,
                               const Ellipsoid& ellipsoid,
                               const GeodPoint& origin, RefBody refBody)
    : m_input(input)
    , m_output(output)
    , m_ell(ellipsoid)
    , m_origin(origin)
    , m_refBody(refBody)
{}

StateWithCovariance CoordConverter::convert(const Eigen::VectorXd& position,
                                            const Eigen::MatrixXd& covariance) const
{
    if (m_input == m_output) return { position, covariance };

    StateWithCovariance out;

    if (m_input == InputCoordSystem::ECEF) {
        if      (m_output == InputCoordSystem::GEOD)
            trEcef2Geod  (position, covariance, m_ell,      out.position, out.covariance);
        else if (m_output == InputCoordSystem::ENU)
            trEcef2Enu   (position, covariance, m_origin, m_refBody, m_ell, out.position, out.covariance);
        else if (m_output == InputCoordSystem::SPHERE)
            trEcef2Sphere(position, covariance,             out.position, out.covariance);
    } else if (m_input == InputCoordSystem::GEOD) {
        if      (m_output == InputCoordSystem::ECEF)
            trGeod2Ecef  (position, covariance, m_ell,      out.position, out.covariance);
        else if (m_output == InputCoordSystem::ENU)
            trGeod2Enu   (position, covariance, m_origin, m_ell, out.position, out.covariance);
        else if (m_output == InputCoordSystem::SPHERE)
            trGeod2Sphere(position, covariance, m_ell,      out.position, out.covariance);
    } else if (m_input == InputCoordSystem::ENU) {
        if      (m_output == InputCoordSystem::ECEF)
            trEnu2Ecef   (position, covariance, m_origin, m_refBody, m_ell, out.position, out.covariance);
        else if (m_output == InputCoordSystem::GEOD)
            trEnu2Geod   (position, covariance, m_origin, m_ell, out.position, out.covariance);
        else if (m_output == InputCoordSystem::SPHERE)
            trEnu2Sphere (position, covariance, m_origin, m_refBody, m_ell, out.position, out.covariance);
    } else if (m_input == InputCoordSystem::SPHERE) {
        if      (m_output == InputCoordSystem::ECEF)
            trSphere2Ecef(position, covariance,             out.position, out.covariance);
        else if (m_output == InputCoordSystem::GEOD)
            trSphere2Geod(position, covariance, m_ell,      out.position, out.covariance);
        else if (m_output == InputCoordSystem::ENU)
            trSphere2Enu (position, covariance, m_origin, m_refBody, m_ell, out.position, out.covariance);
    }
    return out;
}

Eigen::Vector3d metresPerUnit(InputCoordSystem system, const Eigen::VectorXd& position,
                              const Ellipsoid& ell)
{
    const double lat = position(0) * DEG2RAD;
    switch (system) {
        case InputCoordSystem::GEOD:
            return { (ell.M(lat) + position(2)) * DEG2RAD,
                     (ell.N(lat) + position(2)) * std::cos(lat) * DEG2RAD, 1.0 };
        case InputCoordSystem::SPHERE:
            return { position(2) * DEG2RAD, position(2) * std::cos(lat) * DEG2RAD, 1.0 };
        case InputCoordSystem::ECEF:
        case InputCoordSystem::ENU:
            break;
    }
    return Eigen::Vector3d::Ones();
}

} // namespace loki::geodesy
