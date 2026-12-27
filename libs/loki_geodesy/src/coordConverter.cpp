#include <loki/geodesy/coordConverter.hpp>

#include <loki/core/exceptions.hpp>

#include <cmath>
#include <numbers>
#include <utility>

using namespace loki;
using namespace loki::math;

namespace loki::geodesy {

namespace {

constexpr double DEG2RAD      = std::numbers::pi / 180.0;
constexpr double ARCSEC2DEG   = 1.0 / 3600.0;
constexpr double MIN_PARALLEL = 1.0;    // [m/deg]; below this the point is at a pole

/// Jacobian of the map coordinates and h by (latitude [deg], longitude [deg], h).
Eigen::Matrix3d degreesJacobian(const SystemDefinition& map, const GeodPoint& point)
{
    if (map.jtsk) return map.jtsk->jacobian(point);
    Eigen::Matrix3d j     = Eigen::Matrix3d::Identity();
    j.topLeftCorner<2, 2>() = map.projection->jacobian(point.lat, point.lon) * DEG2RAD;
    return j;
}

/// Map position (or latitude and longitude) and height to geodetic coordinates.
GeodPoint toGeodetic(InputCoordSystem system, const SystemDefinition& d, const Eigen::Vector3d& p)
{
    GeodPoint g{p(0), p(1), p(2)};
    if (system == InputCoordSystem::JTSK) {
        g = d.jtsk->inverse(p.head<2>(), p(2));
    } else if (isProjected(system)) {
        g   = d.projection->inverse(p(0), p(1));
        g.h = p(2);
    }
    if (!d.heights) return g;
    g.h = p(2) + d.heights->anomaly(g.lat, g.lon);
    // The Czech key depends on the ellipsoidal height, which is known only now. The
    // position moves by less than 1 mm and the anomaly does not change.
    if (system == InputCoordSystem::JTSK) g = d.jtsk->inverse(p.head<2>(), g.h);
    return g;
}

/// Geodetic coordinates to the map position and height.
Eigen::Vector3d fromGeodetic(InputCoordSystem system, const SystemDefinition& d, const GeodPoint& g)
{
    Eigen::Vector3d p(g.lat, g.lon, g.h);
    if (d.heights) p(2) -= d.heights->anomaly(g.lat, g.lon);
    if (system == InputCoordSystem::JTSK) {
        p.head<2>() = d.jtsk->forward(g);
    } else if (isProjected(system)) {
        const MapPoint m = d.projection->forward(g.lat, g.lon);
        p.head<2>() << m.easting, m.northing;
    }
    return p;
}

void requireDefinition(InputCoordSystem system, const SystemDefinition& d)
{
    const bool jtsk = system == InputCoordSystem::JTSK;
    if ((jtsk && !d.jtsk) || (isProjected(system) && !jtsk && !d.projection)) {
        throw ConfigException("CoordConverter: the parameters of the map projection are missing.");
    }
    if (d.heights && !isProjected(system) && system != InputCoordSystem::GEOD) {
        throw ConfigException("CoordConverter: " + systemName(system) + " has no national heights.");
    }
}

/// Converts the covariance and the velocity (if any); the position stays as it is.
void applyJacobian(StateWithCovariance& state, const Eigen::Matrix3d& j)
{
    const Eigen::Index n    = state.position.size();
    Eigen::MatrixXd    full = Eigen::MatrixXd::Zero(n, n);
    for (Eigen::Index i = 0; i < n; i += 3) full.block<3, 3>(i, i) = j;
    if (n > 3) state.position.tail<3>() = (j * state.position.tail<3>()).eval();
    state.covariance = full * state.covariance * full.transpose();
}

} // namespace

std::string systemName(InputCoordSystem system)
{
    switch (system) {
        case InputCoordSystem::ECEF:   return "ECEF";
        case InputCoordSystem::GEOD:   return "GEOD";
        case InputCoordSystem::SPHERE: return "SPHERE";
        case InputCoordSystem::ENU:    return "ENU";
        case InputCoordSystem::UTM:    return "UTM";
        case InputCoordSystem::LAEA:   return "LAEA";
        case InputCoordSystem::LCC:    return "LCC";
        case InputCoordSystem::JTSK:   return "JTSK";
    }
    return "UNKNOWN";
}

CoordConverter::CoordConverter(InputCoordSystem input, InputCoordSystem output,
                               const Ellipsoid& ellipsoid,
                               const GeodPoint& origin, RefBody refBody,
                               SystemDefinition inputDefinition,
                               SystemDefinition outputDefinition,
                               std::optional<FrameTransform> frame)
    : m_input(input)
    , m_output(output)
    , m_ell(ellipsoid)
    , m_origin(origin)
    , m_refBody(refBody)
    , m_inputDefinition(std::move(inputDefinition))
    , m_outputDefinition(std::move(outputDefinition))
    , m_frame(std::move(frame))
{
    requireDefinition(m_input, m_inputDefinition);
    requireDefinition(m_output, m_outputDefinition);
}

StateWithCovariance CoordConverter::convert(const Eigen::VectorXd& position,
                                            const Eigen::MatrixXd& covariance) const
{
    StateWithCovariance state{position, covariance};
    if (m_frame) {
        state = _inputTo(InputCoordSystem::ECEF, std::move(state));
        const AffineMap map = m_frame->map(position.size());
        state.position      = (map.matrix * state.position + map.offset).eval();
        state.covariance    = (map.matrix * state.covariance * map.matrix.transpose()).eval();
        return _toOutput(InputCoordSystem::ECEF, std::move(state));
    }
    const bool nationalHeights = m_inputDefinition.heights || m_outputDefinition.heights;
    if (m_input == m_output && !nationalHeights) return state;
    if (!isProjected(m_input) && !m_inputDefinition.heights) return _toOutput(m_input, std::move(state));
    return _toOutput(InputCoordSystem::GEOD, _inputTo(InputCoordSystem::GEOD, std::move(state)));
}

GeodPoint CoordConverter::geodeticOfOutput(const Eigen::VectorXd& position) const
{
    return toGeodetic(m_output, m_outputDefinition, position.head<3>());
}

Eigen::Vector3d CoordConverter::frameShift(const Eigen::VectorXd& position) const
{
    if (!m_frame) return Eigen::Vector3d::Zero();
    const Eigen::Index        n     = position.size();
    const StateWithCovariance ecef  =
        _inputTo(InputCoordSystem::ECEF, {position, Eigen::MatrixXd::Zero(n, n)});
    const AffineMap           map   = m_frame->map(n);
    const Eigen::VectorXd     moved = map.matrix * ecef.position + map.offset;
    const Eigen::Vector3d     x     = ecef.position.head<3>();
    const GeodPoint           g     = ecef2geod({x(0), x(1), x(2)}, m_ell);
    return ecefEnuRotMat(g.lat, g.lon) * (moved.head<3>() - x);
}

StateWithCovariance CoordConverter::_inputTo(InputCoordSystem to, StateWithCovariance state) const
{
    if (!isProjected(m_input) && !m_inputDefinition.heights) return _convertSpatial(m_input, to, state);
    const GeodPoint g = toGeodetic(m_input, m_inputDefinition, state.position.head<3>());
    if (isProjected(m_input)) applyJacobian(state, degreesJacobian(m_inputDefinition, g).inverse());
    state.position.head<3>() << g.lat, g.lon, g.h;
    return _convertSpatial(InputCoordSystem::GEOD, to, state);
}

StateWithCovariance CoordConverter::_toOutput(InputCoordSystem from, StateWithCovariance state) const
{
    if (!isProjected(m_output) && !m_outputDefinition.heights) {
        return _convertSpatial(from, m_output, state);
    }
    state = _convertSpatial(from, InputCoordSystem::GEOD, state);
    const GeodPoint g{state.position(0), state.position(1), state.position(2)};
    if (isProjected(m_output)) applyJacobian(state, degreesJacobian(m_outputDefinition, g));
    state.position.head<3>() = fromGeodetic(m_output, m_outputDefinition, g);
    return state;
}

StateWithCovariance CoordConverter::_convertSpatial(InputCoordSystem from, InputCoordSystem to,
                                                    const StateWithCovariance& state) const
{
    if (from == to) return state;

    const Eigen::VectorXd& position   = state.position;
    const Eigen::MatrixXd& covariance = state.covariance;
    StateWithCovariance    out;

    if (from == InputCoordSystem::ECEF) {
        if      (to == InputCoordSystem::GEOD)
            trEcef2Geod  (position, covariance, m_ell,      out.position, out.covariance);
        else if (to == InputCoordSystem::ENU)
            trEcef2Enu   (position, covariance, m_origin, m_refBody, m_ell, out.position, out.covariance);
        else if (to == InputCoordSystem::SPHERE)
            trEcef2Sphere(position, covariance,             out.position, out.covariance);
    } else if (from == InputCoordSystem::GEOD) {
        if      (to == InputCoordSystem::ECEF)
            trGeod2Ecef  (position, covariance, m_ell,      out.position, out.covariance);
        else if (to == InputCoordSystem::ENU)
            trGeod2Enu   (position, covariance, m_origin, m_ell, out.position, out.covariance);
        else if (to == InputCoordSystem::SPHERE)
            trGeod2Sphere(position, covariance, m_ell,      out.position, out.covariance);
    } else if (from == InputCoordSystem::ENU) {
        if      (to == InputCoordSystem::ECEF)
            trEnu2Ecef   (position, covariance, m_origin, m_refBody, m_ell, out.position, out.covariance);
        else if (to == InputCoordSystem::GEOD)
            trEnu2Geod   (position, covariance, m_origin, m_ell, out.position, out.covariance);
        else if (to == InputCoordSystem::SPHERE)
            trEnu2Sphere (position, covariance, m_origin, m_refBody, m_ell, out.position, out.covariance);
    } else if (from == InputCoordSystem::SPHERE) {
        if      (to == InputCoordSystem::ECEF)
            trSphere2Ecef(position, covariance,             out.position, out.covariance);
        else if (to == InputCoordSystem::GEOD)
            trSphere2Geod(position, covariance, m_ell,      out.position, out.covariance);
        else if (to == InputCoordSystem::ENU)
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
        case InputCoordSystem::UTM:
        case InputCoordSystem::LAEA:
        case InputCoordSystem::LCC:
        case InputCoordSystem::JTSK:
            break;
    }
    return Eigen::Vector3d::Ones();
}

Eigen::MatrixXd covarianceInPositionUnits(const Eigen::MatrixXd& covariance,
                                          InputCoordSystem system,
                                          const Eigen::VectorXd& position,
                                          const std::string& lengthUnit,
                                          const std::string& angleUnit, const Ellipsoid& ell)
{
    Eigen::Vector3d unit = Eigen::Vector3d::Constant(metresPerLengthUnit(lengthUnit));
    if (system == InputCoordSystem::GEOD || system == InputCoordSystem::SPHERE) {
        if (angleUnit == "length") {
            const Eigen::Vector3d metres = metresPerUnit(system, position, ell);
            if (metres(1) < MIN_PARALLEL) {
                throw DataException("angle_unit \"length\" cannot be used at a pole: "
                                    "the longitude has no length there.");
            }
            unit(0) /= metres(0);
            unit(1) /= metres(1);
        } else {
            unit(0) = unit(1) = angleUnit == "arcsec" ? ARCSEC2DEG : 1.0;
        }
    }
    const Eigen::VectorXd d = unit.replicate(position.size() / 3, 1);
    return d.asDiagonal() * covariance * d.asDiagonal();
}

double metresPerLengthUnit(const std::string& lengthUnit)
{
    if (lengthUnit == "m")  return 1.0;
    if (lengthUnit == "cm") return 1.0e-2;
    if (lengthUnit == "mm") return 1.0e-3;
    throw ConfigException("Unknown unit of length: " + lengthUnit);
}

} // namespace loki::geodesy
