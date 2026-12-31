#pragma once

#include <array>
#include <cstddef>
#include <filesystem>
#include <vector>

namespace loki::geodesy {

/// @brief Mean radius of the spherical Earth models [m].
inline constexpr double EARTH_MODEL_RADIUS = 6371000.0;

/// @brief Cubic polynomial c0 + c1 x + c2 x^2 + c3 x^3 of x = radius / Earth radius.
using RadialPolynomial = std::array<double, 4>;

/// @brief Spherical shell of the Earth.
struct EarthLayer {
    double           top{0.0};      ///< Outer radius [m].
    RadialPolynomial density{};     ///< [kg/m^3]
    RadialPolynomial vp{};          ///< Speed of longitudinal waves [m/s].
    RadialPolynomial vs{};          ///< Speed of transversal waves [m/s], zero in a fluid.
};

/// @brief Properties of the Earth at one radius.
struct EarthProperties {
    double density{0.0};            ///< [kg/m^3]
    double lambda{0.0};             ///< First elastic constant of Lame [Pa].
    double mu{0.0};                 ///< Shear modulus [Pa].
    double gravity{0.0};            ///< [m/s^2]
};

/**
 * @brief Spherical, elastic, isotropic Earth made of shells.
 */
class EarthModel {
public:

    /**
     * @brief Takes the shells from the centre to the surface.
     * @throws DataException if radii do not grow, a property is not physical, the surface
     *         is fluid, or solid rock outside the inner core lies under a fluid.
     */
    explicit EarthModel(std::vector<EarthLayer> layers);

    /// @brief Shells from the centre to the surface.
    [[nodiscard]] const std::vector<EarthLayer>& layers() const { return m_layers; }

    /// @brief Inner radius of a shell [m].
    [[nodiscard]] double bottom(std::size_t layer) const { return m_radii[layer]; }

    /// @brief Properties in a shell at a radius [m].
    [[nodiscard]] EarthProperties at(std::size_t layer, double radius) const;

    /// @brief Shells up to the outermost fluid one, 0 = the whole Earth is solid.
    [[nodiscard]] std::size_t fluidLayers() const { return m_fluidLayers; }

    [[nodiscard]] double radius() const { return m_radii.back(); }      ///< [m]
    [[nodiscard]] double mass() const { return m_masses.back(); }       ///< [kg]
    [[nodiscard]] double surfaceGravity() const;                        ///< [m/s^2]

private:
    std::vector<EarthLayer> m_layers;
    std::vector<double>     m_radii;        ///< Of the boundaries, first 0.
    std::vector<double>     m_masses;       ///< Inside the boundaries.
    std::size_t             m_fluidLayers{0};

    [[nodiscard]] double _shellMass(std::size_t layer, double from, double to) const;
};

/**
 * @brief Preliminary Reference Earth Model (Dziewonski, Anderson 1981), isotropic.
 *
 * The ocean, the upper 3 km of the original model, is replaced by the rock below it, so
 * that the model describes a continent.
 */
[[nodiscard]] EarthModel preliminaryEarth();

/**
 * @brief Continental PREM with own upper layers from a text file.
 *
 * One layer in a line from the surface down: thickness [km]; density [kg/m^3];
 * vp [km/s]; vs [km/s]. PREM continues below the last layer.
 *
 * @throws FileNotFoundException, ParseException, DataException.
 */
[[nodiscard]] EarthModel loadCrust(const std::filesystem::path& path, char delimiter);

} // namespace loki::geodesy
