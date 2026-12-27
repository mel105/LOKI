#pragma once

#include <loki/geodesy/coordTransform.hpp>
#include <loki/geodesy/geodeticGrid.hpp>
#include <loki/geodesy/mapProjection.hpp>
#include <loki/math/ellipsoid.hpp>

#include <Eigen/Dense>
#include <memory>
#include <string>
#include <vector>

namespace loki::geodesy {

/// @brief Realisations of S-JTSK.
enum class JtskRealisation {
    SK,         ///< Slovakia, the legal S-JTSK: JTSK03 and the official grid.
    SK_JTSK03,  ///< Slovakia, JTSK03: only the official transformation key.
    CZ          ///< Czechia, S-JTSK: S-JTSK/05 and the correction table of CUZK.
};

/// @brief Realisation of a config name: "sk", "sk_jtsk03", "cz".
/// @throws ConfigException for an unknown name.
[[nodiscard]] JtskRealisation jtskRealisationFromString(const std::string& name);

/**
 * @brief Conversion between ETRS89 (ETRF2000) and the plane of S-JTSK.
 *
 * Slovakia (GKU, technical report 2014): the ellipsoidal height is set to zero,
 * seven parameters with the full rotation matrix, the shift grid JTSK03 to JTSK
 * in latitude and longitude, Krovak projection.
 * Czechia (VUGTK and CUZK, method of 2010): seven parameters with the linearised
 * matrix, modified Krovak projection, correction table with biquadratic interpolation.
 *
 * The inverse is computed from the forward formulas, so both directions agree
 * to better than 0.001 mm.
 */
class SjtskSystem {
public:

    /**
     * @brief Loads the grid of the realisation.
     * @param realisation Which S-JTSK.
     * @param eastNorth   False: Y to the west and X to the south, both positive.
     *                    True: easting and northing, both negative (EPSG:5514).
     * @throws FileNotFoundException if the grid is missing.
     */
    SjtskSystem(JtskRealisation realisation, bool eastNorth);

    /**
     * @brief ETRS89 latitude, longitude [deg], height [m] to S-JTSK: (Y, X) or (E, N).
     * @throws DataException outside the area of the grid.
     */
    [[nodiscard]] Eigen::Vector2d forward(const GeodPoint& etrs89) const;

    /**
     * @brief S-JTSK to ETRS89 latitude and longitude.
     * @param plane (Y, X) or (E, N) [m].
     * @param h     Ellipsoidal height in ETRS89 [m], copied to the result.
     * @throws DataException outside the area of the grid.
     */
    [[nodiscard]] GeodPoint inverse(const Eigen::Vector2d& plane, double h) const;

    /**
     * @brief d(plane, h) / d(latitude [deg], longitude [deg], h) of forward().
     *
     * The gradients of the grids (below 1e-3) are neglected.
     */
    [[nodiscard]] Eigen::Matrix3d jacobian(const GeodPoint& etrs89) const;

    /**
     * @brief Length on the Bessel ellipsoid / length at the height of the point.
     *
     * Contains the scale of the key. The deformation of the network, which is in
     * the grids, is not included.
     */
    [[nodiscard]] double heightFactor(const GeodPoint& etrs89) const;

    /// @brief Distortion of the Krovak projection at a point in ETRS89, without the grids.
    [[nodiscard]] ProjectionDistortion distortion(const GeodPoint& etrs89) const;

    /// @brief Name for the user, e.g. "S-JTSK (SK)".
    [[nodiscard]] std::string name() const;

    /// @brief Method and official accuracy for the protocol.
    [[nodiscard]] std::string description() const;

    /// @brief True when the coordinates are easting and northing.
    [[nodiscard]] bool eastNorth() const noexcept { return m_eastNorth; }

private:
    JtskRealisation                     m_realisation;
    bool                                m_eastNorth;
    MapProjection                       m_krovak;
    Eigen::Matrix3d                     m_rotation;     ///< Rotation and scale of the key.
    Eigen::Vector3d                     m_translation;
    std::shared_ptr<const GeodeticGrid> m_grid;         ///< Not for SK_JTSK03.

    [[nodiscard]] double    _sign() const noexcept { return m_eastNorth ? 1.0 : -1.0; }
    [[nodiscard]] double    _heightOfKey(double h) const noexcept;
    /// Point on the Bessel ellipsoid before the correction by a grid.
    [[nodiscard]] GeodPoint _besselOfKey(const GeodPoint& etrs89) const;
};

/// @brief Models of the difference between ellipsoidal and national heights.
enum class HeightReference {
    BPV_SK,       ///< Baltic after adjustment, Slovakia: DVRM05.
    BPV_CZ,       ///< Baltic after adjustment, Czechia: CR-2005.
    EVRF2007_SK   ///< EVRF2007, Slovakia: DMQSK2014-E.
};

/// @brief Reference of a config name: "bpv_sk", "bpv_cz", "evrf2007_sk".
/// @throws ConfigException for an unknown name.
[[nodiscard]] HeightReference heightReferenceFromString(const std::string& name);

/**
 * @brief Normal heights H = h - zeta with the height anomaly zeta from an official grid.
 */
class HeightSystem {
public:

    /// @brief Loads the grid.
    /// @throws FileNotFoundException if it is missing.
    explicit HeightSystem(HeightReference reference);

    /// @brief Height anomaly [m] at a position in ETRS89 [deg].
    /// @throws DataException outside the area of the grid.
    [[nodiscard]] double anomaly(double latDeg, double lonDeg) const;

    /// @brief Name of the heights, "Bpv" or "EVRF2007".
    [[nodiscard]] std::string name() const;

    /// @brief Model and its official accuracy for the protocol.
    [[nodiscard]] std::string description() const;

private:
    HeightReference                     m_reference;
    std::shared_ptr<const GeodeticGrid> m_grid;
};

} // namespace loki::geodesy
