#pragma once

#include <loki/geodesy/earthOrientation.hpp>
#include <loki/geodesy/gravityField.hpp>
#include <loki/geodesy/twoLineElements.hpp>

#include <memory>
#include <vector>

namespace loki::geodesy {

/// @brief Orbit of a satellite: position and velocity at any time.
class SatelliteOrbit {
public:
    virtual ~SatelliteOrbit() = default;

    /// @brief Position and velocity in GCRS.
    /// @throws DataException for a time outside the computed interval.
    [[nodiscard]] virtual OrbitState at(const SkyTime& time) const = 0;
};

/// @brief Ellipse of Kepler: the Earth is a point mass and nothing else acts.
class KeplerianOrbit : public SatelliteOrbit {
public:
    /// @brief Ellipse given by one position and velocity in GCRS.
    KeplerianOrbit(const SkyTime& epoch, const OrbitState& state);

    [[nodiscard]] OrbitState at(const SkyTime& time) const override;

private:
    SkyTime       m_epoch;
    OrbitElements m_elements;
};

/// @brief Forces of NumericalOrbit besides the attraction of a point mass.
struct OrbitForces {
    int  degree{12};            ///< Of the gravity field, 0 = point mass.
    bool flattening{true};      ///< Term J2 of the gravity field.
    bool others{true};          ///< Other terms of the gravity field.
    bool sun{true};
    bool moon{true};
    /// Pressure of the sunlight: coefficient (1 = black, 2 = mirror) * area / mass [m^2/kg], 0 = none.
    double sunlight{0.0};
};

/**
 * @brief Orbit by numerical integration of the equation of motion.
 *
 * Extrapolation of Gragg, Bulirsch and Stoer, error under 1 mm a day. The
 * pressure of the sunlight acts away from the Sun. The drag of the air and the tides are not included.
 */
class NumericalOrbit : public SatelliteOrbit {
public:
    /**
     * @brief Integrates from the epoch to both ends of the interval.
     * @param state Position and velocity at the epoch in GCRS.
     * @throws DataException if the satellite falls to the Earth, or leaves it.
     */
    NumericalOrbit(const SkyTime& epoch, const OrbitState& state, const OrbitForces& forces,
                   std::shared_ptr<const EarthOrientation> earth, const SkyTime& first, const SkyTime& last);

    [[nodiscard]] OrbitState at(const SkyTime& time) const override;

private:
    struct Node {
        double          t{0.0};         ///< Seconds from the epoch.
        OrbitState      state;
        Eigen::Vector3d acceleration{Eigen::Vector3d::Zero()};
    };

    SkyTime                                 m_epoch;
    OrbitForces                             m_forces;
    GravityField                            m_field;
    std::shared_ptr<const EarthOrientation> m_earth;
    std::vector<Node>                       m_nodes;    ///< In the order of time.

    [[nodiscard]] Eigen::Vector3d _acceleration(double t, const Eigen::Vector3d& position) const;
    [[nodiscard]] OrbitState      _step(double t, const OrbitState& from, double length) const;
    [[nodiscard]] std::vector<Node> _integrate(const OrbitState& state, double end) const;
};

/**
 * @brief Orbit from two-line elements by the model SGP4 (code of D. Vallado, constants WGS72).
 *
 * The accuracy is about 1 km at the epoch of the elements and gets worse by 1 - 3 km a day.
 */
class TleOrbit : public SatelliteOrbit {
public:
    /// @throws DataException for elements that SGP4 refuses.
    TleOrbit(const TwoLineElements& elements, std::shared_ptr<const EarthOrientation> earth);
    ~TleOrbit() override;

    [[nodiscard]] OrbitState at(const SkyTime& time) const override;

    /// @brief Output of SGP4 in its own system TEME (true equator, mean equinox of date).
    [[nodiscard]] OrbitState teme(const SkyTime& time) const;

private:
    struct Model;       ///< Hides the C structure of SGP4.

    SkyTime                                 m_epoch;
    std::shared_ptr<const EarthOrientation> m_earth;
    std::unique_ptr<const Model>            m_model;
};

} // namespace loki::geodesy
