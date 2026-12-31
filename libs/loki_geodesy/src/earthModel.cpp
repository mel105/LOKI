#include <loki/geodesy/earthModel.hpp>

#include "textTable.hpp"

#include <loki/core/exceptions.hpp>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <string>
#include <utility>

using namespace loki;

namespace loki::geodesy {

namespace {

constexpr double GRAVITATION     = 6.67430e-11;     // CODATA 2018 [m^3 kg^-1 s^-2]
constexpr double FULL_SPHERE     = 4.0 * std::numbers::pi;
constexpr double KILO            = 1000.0;
constexpr double MAX_INNER_CORE  = 0.5;             // of the Earth radius
constexpr double MAX_CRUST_KM    = 200.0;           // deeper layers of PREM are well known

double value(const RadialPolynomial& c, double x)
{
    return c[0] + x * (c[1] + x * (c[2] + x * c[3]));
}

/// Layer in the units of the PREM paper: km, g/cm^3, km/s.
EarthLayer prem(double topKm, RadialPolynomial density, RadialPolynomial vp, RadialPolynomial vs)
{
    for (RadialPolynomial* p : {&density, &vp, &vs}) {
        for (double& c : *p) c *= KILO;
    }
    return {topKm * KILO, density, vp, vs};
}

std::vector<EarthLayer> premLayers()
{
    const RadialPolynomial lowerMantle{7.9565, -6.4761, 5.5283, -3.0807};
    return {
        prem(1221.5, {13.0885, 0.0, -8.8381}, {11.2622, 0.0, -6.3640}, {3.6678, 0.0, -4.4475}),
        prem(3480.0, {12.5815, -1.2638, -3.6426, -5.5281}, {11.0487, -4.0362, 4.8023, -13.5732}, {}),
        prem(3630.0, lowerMantle, {15.3891, -5.3181, 5.5242, -2.5514}, {6.9254, 1.4672, -2.0834, 0.9783}),
        prem(5600.0, lowerMantle, {24.9520, -40.4673, 51.4832, -26.6419},
             {11.1671, -13.7818, 17.4575, -9.2777}),
        prem(5701.0, lowerMantle, {29.2766, -23.6027, 5.5242, -2.5514},
             {22.3459, -17.2473, -2.0834, 0.9783}),
        prem(5771.0, {5.3197, -1.4836}, {19.0957, -9.8672}, {9.9839, -4.9324}),
        prem(5971.0, {11.2494, -8.0298}, {39.7027, -32.6166}, {22.3512, -18.5856}),
        prem(6151.0, {7.1089, -3.8045}, {20.3926, -12.2569}, {8.9496, -4.4597}),
        prem(6346.6, {2.6910, 0.6924}, {4.1875, 3.9382}, {2.1519, 2.3481}),
        prem(6356.0, {2.9}, {6.8}, {3.9}),
        prem(6371.0, {2.6}, {5.8}, {3.2}),
    };
}

} // namespace

EarthModel::EarthModel(std::vector<EarthLayer> layers) : m_layers(std::move(layers))
{
    if (m_layers.empty()) throw DataException("EarthModel: no layers.");
    m_radii.push_back(0.0);
    for (const EarthLayer& l : m_layers) {
        if (!(std::isfinite(l.top) && l.top > m_radii.back())) {
            throw DataException("EarthModel: the radii of the layers must grow.");
        }
        m_radii.push_back(l.top);
    }
    m_masses.push_back(0.0);
    for (std::size_t i = 0; i < m_layers.size(); ++i) {
        m_masses.push_back(m_masses.back() + _shellMass(i, m_radii[i], m_radii[i + 1]));
    }
    double solidTop = 0.0;
    for (std::size_t i = 0; i < m_layers.size(); ++i) {
        for (const double r : {m_radii[i], 0.5 * (m_radii[i] + m_radii[i + 1]), m_radii[i + 1]}) {
            const double x  = r / radius();
            const double vs = value(m_layers[i].vs, x);
            const double vp = value(m_layers[i].vp, x);
            // Bulk modulus must be positive.
            if (!(value(m_layers[i].density, x) > 0.0) || !(vs >= 0.0) || !(3.0 * vp * vp > 4.0 * vs * vs)) {
                throw DataException("EarthModel: layer with the top at " + std::to_string(m_layers[i].top / KILO)
                                    + " km needs a positive density and vp larger than 1.155 vs.");
            }
        }
        if (value(m_layers[i].vs, 0.5 * (m_radii[i] + m_radii[i + 1]) / radius()) > 0.0) {
            solidTop = m_radii[i + 1];
        } else {
            m_fluidLayers = i + 1;
            if (solidTop > MAX_INNER_CORE * radius()) {
                throw DataException("EarthModel: a fluid layer can be only in the core.");
            }
        }
    }
    if (m_fluidLayers == m_layers.size()) throw DataException("EarthModel: the surface must be solid.");
}

double EarthModel::_shellMass(std::size_t layer, double from, double to) const
{
    double mass = 0.0, scale = 1.0;
    for (std::size_t k = 0; k < m_layers[layer].density.size(); ++k) {
        const double power = static_cast<double>(k + 3);
        mass  += m_layers[layer].density[k] * scale * (std::pow(to, power) - std::pow(from, power)) / power;
        scale /= radius();
    }
    return FULL_SPHERE * mass;
}

EarthProperties EarthModel::at(std::size_t layer, double r) const
{
    const EarthLayer& l  = m_layers[layer];
    const double      x  = r / radius();
    const double      vp = value(l.vp, x);
    const double      vs = value(l.vs, x);
    EarthProperties   p;
    p.density = value(l.density, x);
    p.mu      = p.density * vs * vs;
    p.lambda  = p.density * vp * vp - 2.0 * p.mu;
    p.gravity = GRAVITATION * (m_masses[layer] + _shellMass(layer, m_radii[layer], r)) / (r * r);
    return p;
}

double EarthModel::surfaceGravity() const { return GRAVITATION * mass() / (radius() * radius()); }

EarthModel preliminaryEarth() { return EarthModel(premLayers()); }

EarthModel loadCrust(const std::filesystem::path& path, char delimiter)
{
    constexpr std::size_t   COLUMNS = 4;
    std::vector<EarthLayer> crust;
    double                  depthKm = 0.0;
    readLines(path, delimiter, COLUMNS, [&](const Cells& cells) {
        const double thickness = cells.number(0, "the thickness [km]");
        if (!(thickness > 0.0)) throw DataException(cells.where + ": the thickness must be positive.");
        EarthLayer l;
        l.top        = EARTH_MODEL_RADIUS - depthKm * KILO;
        l.density[0] = cells.number(1, "the density [kg/m^3]");
        l.vp[0]      = cells.number(2, "vp [km/s]") * KILO;
        l.vs[0]      = cells.number(3, "vs [km/s]") * KILO;
        if (!(l.vs[0] > 0.0)) throw DataException(cells.where + ": vs of a rock must be positive.");
        depthKm += thickness;
        crust.push_back(l);
    });
    if (crust.empty()) throw DataException("No layers in '" + path.string() + "'");
    if (depthKm > MAX_CRUST_KM) {
        throw DataException("'" + path.string() + "': the layers must not be deeper than 200 km together.");
    }
    const double            base = EARTH_MODEL_RADIUS - depthKm * KILO;
    std::vector<EarthLayer> layers;
    double                  below = 0.0;
    for (EarthLayer l : premLayers()) {
        if (below >= base) break;
        below = l.top;
        l.top = std::min(l.top, base);
        layers.push_back(l);
    }
    layers.insert(layers.end(), crust.rbegin(), crust.rend());
    return EarthModel(std::move(layers));
}

} // namespace loki::geodesy
