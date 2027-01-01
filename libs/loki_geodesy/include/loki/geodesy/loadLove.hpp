#pragma once

#include <loki/geodesy/earthModel.hpp>

#include <vector>

namespace loki::geodesy {

/**
 * @brief Load Love numbers of one degree: answer of the Earth to a load on its surface.
 *
 * The load whose potential is V moves the surface up by h V / g and sideways by l grad(V) / g.
 */
struct LoadLove {
    int    degree{0};
    double h{0.0};          ///< Vertical movement.
    double nl{0.0};         ///< Horizontal movement, degree times l.
};

/// @brief Load Love numbers from degree 0 to infinity.
struct LoveTable {
    std::vector<LoadLove> rows;     ///< Growing degrees; the others are interpolated.
    double hLimit{0.0};             ///< h of infinite degree, the flat Earth of Boussinesq.
    double nlLimit{0.0};            ///< Degree times l of infinite degree.
    double radius{0.0};             ///< Of the Earth [m].
    double mass{0.0};               ///< Of the Earth [kg].
};

/**
 * @brief Load Love numbers of one degree by integration from the inside to the surface.
 *
 * Equations of an elastic, self-gravitating, not rotating sphere (Alterman et al. 1959,
 * Farrell 1972). The core is in hydrostatic equilibrium. Degree 1 is relative to the centre
 * of mass of the solid Earth; degree 0 is the compression by a uniform load.
 *
 * @throws DataException for a negative degree; AlgorithmException if the integration fails.
 */
[[nodiscard]] LoadLove loadLoveNumber(const EarthModel& earth, int degree);

/**
 * @brief Load Love numbers up to the degree where they reach their limit.
 *
 * @throws AlgorithmException if the top layer is so thin that the limit is too far.
 */
[[nodiscard]] LoveTable loadLoveTable(const EarthModel& earth);

} // namespace loki::geodesy
