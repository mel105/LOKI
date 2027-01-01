#pragma once

#include <loki/geodesy/refraction.hpp>
#include <loki/geodesy/sunPosition.hpp>

#include <Eigen/Dense>

#include <optional>
#include <string>
#include <vector>

/**
 * @file sunSights.hpp
 * @brief Measurements of the Sun with a theodolite: azimuth of a target, latitude and longitude.
 *
 * Errors are of two kinds. Random ones (reading, pressing the stopwatch) are independent in every
 * sight. Common ones (correction of the watch, tilt of the instrument, refraction, ...) are the
 * same in all sights, so repeating does not remove them. Both go to the covariance matrix of the
 * sights, and the least squares estimate with this full matrix.
 */
namespace loki::geodesy {

/// @brief One pointing to the Sun.
struct SunSight {
    SkyTime time;
    int     face{1};            ///< Position of the telescope, 1 or 2.
    int     edge{0};            ///< 0 = centre; -1 = left or lower edge, +1 = right or upper edge.
    double  sun{0.0};           ///< Horizontal reading, or measured elevation of the edge [rad].
    double  target{0.0};        ///< Horizontal reading to the target in the same face [rad].
};

/// @brief Standard deviations of the measurement.
struct SightAccuracy {
    double reading{0.0};        ///< Random error of one reading with the pointing [rad].
    double time{0.0};           ///< Random error of one time [s].
    double clock{0.0};          ///< Common error of the watch [s].
    double level{0.0};          ///< Tilt of the vertical axis of the instrument [rad].
    double instrument{0.0};     ///< Error of the axes or of the vertical index [rad], used if one face is measured.
    double site{0.0};           ///< Error of the position of the place in each direction [m], for the azimuth.
    double refractionShare{0.0};///< Error of the refraction as a share of it, for the position.
};

/// @brief One sight after the adjustment.
struct SightResidual {
    SunInSky sun;                       ///< Computed, for the estimated or known place.
    double   observed{0.0};             ///< Azimuth of the target, or elevation of the centre of the Sun [rad].
    double   refraction{0.0};           ///< Removed from the measured elevation [rad].
    double   correction{0.0};           ///< Adjusted minus measured [rad].
    double   sigma{0.0};                ///< Of the measured value, random and common errors [rad].
    double   pValue{1.0};               ///< Chance of such a correction without a gross error, NaN = not checked.
    bool     used{true};                ///< False = left out as a gross error.
};

/// @brief Values common to both tasks.
struct SightAdjustment {
    std::vector<SightResidual> sights;
    int                        dof{0};
    double                     vTPv{0.0};
    double                     pValue{1.0};         ///< Of the whole adjustment, NaN without redundancy.
    double                     varianceFactor{1.0}; ///< The covariance is multiplied by it; 1 = agrees with the accuracy.
    std::optional<double>      instrument;          ///< Error of the axes or of the index [rad], from both faces.
    double                     instrumentSigma{0.0};
};

/// @brief Azimuth of the target.
struct TargetAzimuth {
    double          azimuth{0.0};       ///< In [0, 2 pi) [rad].
    double          sigma{0.0};         ///< All errors [rad].
    double          randomSigma{0.0};   ///< Only the random ones, this part falls with more sights [rad].
    SightAdjustment adjustment;
};

/// @brief Latitude and longitude from elevations of the Sun.
struct SunFix {
    SkySite                site;
    Eigen::Matrix2d        covariance{Eigen::Matrix2d::Zero()};         ///< North, east [m^2].
    Eigen::Matrix2d        randomCovariance{Eigen::Matrix2d::Zero()};   ///< Only the random errors.
    SightAdjustment        adjustment;
    std::optional<SkySite> other;       ///< Another place that fits the sights too.
};

/**
 * @brief Azimuth of a target from horizontal readings to the Sun and to the target.
 *
 * The azimuth of the Sun comes from the time and the place. If both faces are measured, the error
 * of the axes of the theodolite is estimated, otherwise it stays in the accuracy.
 *
 * @param sights       At least one; `sun` and `target` are horizontal readings, clockwise.
 * @param significance Of the tests for gross errors, in (0, 1).
 * @throws DataException if the Sun was under the horizon in one of the sights.
 */
[[nodiscard]] TargetAzimuth targetAzimuth(const std::vector<SunSight>& sights, const SkySite& site,
                                          const SightAccuracy& accuracy, double significance);

/**
 * @brief Place of the observer from measured elevations of the Sun.
 *
 * The approximate position need not be known: all places on the Earth are searched. Two sights
 * usually fit two places; then the one nearer to `guess` is returned and the other one is in
 * SunFix::other.
 *
 * @param sights At least two; `sun` is the seen elevation of the edge with the refraction.
 * @param air    Air of the refraction.
 * @param guess  Expected place; its height is used and kept.
 * @throws DataException for few sights or sights from nearly one direction.
 * @throws ConvergenceException if no place fits.
 */
[[nodiscard]] SunFix sunFix(const std::vector<SunSight>& sights, const Atmosphere& air, const SkySite& guess,
                            const SightAccuracy& accuracy, double significance);

} // namespace loki::geodesy
