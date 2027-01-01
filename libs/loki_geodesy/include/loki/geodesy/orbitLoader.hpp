#pragma once

#include <loki/geodesy/orbitConfig.hpp>
#include <loki/geodesy/orbitElements.hpp>
#include <loki/geodesy/orbitFit.hpp>
#include <loki/geodesy/skyTime.hpp>
#include <loki/geodesy/twoLineElements.hpp>

#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace loki::geodesy {

/// @brief One orbit of the input file.
struct OrbitInput {
    std::string                    name;
    SkyTime                        epoch;
    OrbitState                     state;       ///< At the epoch, GCRS.
    std::optional<TwoLineElements> tle;         ///< Only for the source "tle".
};

/**
 * @brief Reads orbit.file and chooses the satellite of the config.
 *
 * Source "elements", one orbit in a line: name; epoch; semi-major axis [km]; eccentricity; inclination;
 * node; argument of perigee; anomaly [deg], in GCRS. Source "state": name; epoch; x; y; z [m];
 * vx; vy; vz [m/s]. Source "tle": two-line elements, with or without names.
 *
 * @throws FileNotFoundException; ParseException for a wrong line; DataException for no such satellite.
 */
[[nodiscard]] std::vector<OrbitInput> loadOrbits(const OrbitAppConfig& cfg);

/// @brief Positions of one satellite for the task "fit".
struct PositionInput {
    std::string                             name;
    std::vector<ObservedPosition>           positions;              ///< In the order of time.
    bool                                    knownAccuracy{false};   ///< False = all have the same weight.
    std::shared_ptr<const EarthOrientation> earth;                  ///< For the whole interval.
};

/**
 * @brief Reads the positions of one satellite, the chosen one or the first one of the file.
 *
 * Lines: name; epoch; x; y; z [m], and the standard deviation [m], one for all the axes or three.
 *
 * @throws FileNotFoundException; ParseException for a wrong line; DataException for no such satellite.
 */
[[nodiscard]] PositionInput loadPositions(const OrbitAppConfig& cfg);

} // namespace loki::geodesy
