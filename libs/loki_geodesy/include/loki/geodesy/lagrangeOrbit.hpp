#pragma once

#include <loki/geodesy/satelliteOrbit.hpp>

#include <Eigen/Dense>

#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace loki::geodesy {

/// @brief Changes of the mean elements in time.
struct ElementRates {
    double semiMajorAxis{0.0};          ///< [m/s]
    double eccentricity{0.0};           ///< [1/s]
    double inclination{0.0};            ///< [rad/s]
    double node{0.0};                   ///< [rad/s]
    double perigee{0.0};                ///< [rad/s]
    double meanAnomaly{0.0};            ///< Without the mean motion of the ellipse [rad/s].
};

/// @brief Rates of the elements that one force causes, mean of the whole interval.
struct ForceRates {
    std::string  name;      ///< "flattening" | "zonal" | "resonance" | "sun" | "moon" | "sunlight"
    ElementRates rates;
};

/// @brief Revolutions of the satellite that take the same time as some turns of the Earth.
struct OrbitResonance {
    int revolutions{0};
    int days{0};            ///< Turns of the Earth under the plane of the orbit.
};

/**
 * @brief Mean elements of an orbit by the planetary equations of Lagrange.
 *
 * The equations say how fast a disturbing potential R changes the elements. Here R is averaged over
 * one revolution, so only slow changes are left and one step of the integration takes half a day.
 * The equations are written for the elements a, h = e sin(w + O), k = e cos(w + O),
 * p = tan(i/2) sin O, q = tan(i/2) cos O and the mean longitude l = M + w + O, which are regular for circular orbits
 * and for orbits in the equator (Broucke and Cefola 1972). The derivatives of R come from
 * the acceleration, dR/dx = grad R . dr/dx, and the average is a sum over the eccentric longitude.
 * The effect of the periodic changes on the mean ones (second order, J2^2) is included.
 *
 * Terms of the gravity field that depend on the longitude average out, except in a
 * resonance: then the average goes over the common period of the satellite and of the Earth.
 */
class LagrangeOrbit {
public:

    /**
     * @brief Integrates the mean elements from first to last.
     * @param first Time of the state.
     * @param state Position and velocity in GCRS, the periodic changes are removed from its elements.
     * @throws DataException if the orbit is not an ellipse over the Earth, its inclination is over 179
     *         degrees, or last is before first.
     */
    LagrangeOrbit(const SkyTime& first, const OrbitState& state, const OrbitForces& forces,
                  std::shared_ptr<const EarthOrientation> earth, const SkyTime& last);

    /// @brief Mean elements.
    /// @throws DataException for a time outside the interval.
    [[nodiscard]] OrbitElements mean(const SkyTime& time) const;

    /// @brief Mean elements of a state of any orbit with the same forces: the periodic changes are removed.
    [[nodiscard]] OrbitElements meanOf(const SkyTime& time, const OrbitState& state) const;

    /// @brief What the forces cause, one item for each force that is turned on.
    [[nodiscard]] const std::vector<ForceRates>& forces() const { return m_rates; }

    /// @brief Sum of the forces.
    [[nodiscard]] ElementRates total() const;

    /// @brief The resonance with the rotation of the Earth, if there is one.
    [[nodiscard]] std::optional<OrbitResonance> resonance() const
    {
        return m_resonance ? std::optional(m_cycle) : std::nullopt;
    }

private:
    using Vector6 = Eigen::Matrix<double, 6, 1>;

    enum class Kind { FLATTENING, ZONAL, RESONANCE, SUN, MOON, SUNLIGHT };

    struct Part {
        Kind                                kind;
        std::shared_ptr<const GravityField> field;
        std::shared_ptr<const GravityField> zonal;      ///< Subtracted from the field.
    };
    struct Averages {
        Eigen::Matrix<double, 6, Eigen::Dynamic> rates;     ///< One column for every force.
        Vector6                                  periodic;  ///< Osculating minus mean elements now.
    };
    struct Node {
        double  t;          ///< From the first time [s].
        Vector6 x, rate;
    };

    SkyTime                                 m_first;
    OrbitForces                             m_forces;
    std::shared_ptr<const EarthOrientation> m_earth;
    std::vector<Part>                       m_parts;
    std::vector<Part>                       m_daily;            ///< Terms with periodic changes only.
    OrbitResonance                          m_cycle;            ///< Of the satellite and the Earth, exact or near.
    bool                                    m_resonance{false};
    std::vector<Node>                       m_nodes;
    std::vector<ForceRates>                 m_rates;

    [[nodiscard]] Averages _average(const SkyTime& time, const Vector6& mean, const std::vector<Part>& forces,
                                    bool secondOrder) const;
    [[nodiscard]] Vector6  _meanOf(const SkyTime& time, const Vector6& osculating) const;
    [[nodiscard]] Vector6  _start(const OrbitState& state) const;
    void                   _findCycle(const Vector6& mean);
};

/**
 * @brief Mean rates from the zonal terms of the gravity field, first order.
 *
 * The inclination and the node are counted from the equator of the Earth.
 */
[[nodiscard]] ElementRates zonalRates(const OrbitElements& mean, int degree);

/// @brief Turning of the node that keeps the plane of the orbit at the same angle to the Sun, one turn in a year [rad/s].
inline constexpr double SUN_SYNCHRONOUS_RATE = 1.99096871e-7;

/// @brief Inclination of a Sun-synchronous orbit with the other elements unchanged [rad]; nothing if there is none.
[[nodiscard]] std::optional<double> sunSynchronousInclination(const OrbitElements& mean, int degree);

/// @brief Inclination where the flattening does not turn the perigee, 63.43 deg [rad]; 180 deg minus it is the second one.
[[nodiscard]] double criticalInclination();

/// @brief The track on the Earth that repeats.
struct TrackRepetition {
    OrbitResonance cycle;
    double         period{0.0};         ///< Length of the cycle [s].
    double         revolution{0.0};     ///< Time from node to node [s].
    double         shift{0.0};          ///< Of the track after the cycle on the equator, to the east [m].
    double         correction{0.0};     ///< Change of the semi-major axis that makes the shift zero [m].
};

/**
 * @brief Finds the cycle after which the track on the Earth comes closest to itself.
 * @param mean  Mean elements.
 * @param rates Their changes from all the forces.
 * @param maxDays Longest cycle.
 */
[[nodiscard]] TrackRepetition trackRepetition(const OrbitElements& mean, const ElementRates& rates, int maxDays = 30);

} // namespace loki::geodesy
