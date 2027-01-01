#pragma once

#include <loki/geodesy/orbitConfig.hpp>
#include <loki/geodesy/orbitElements.hpp>
#include <loki/geodesy/skyTime.hpp>
#include <loki/geodesy/twoLineElements.hpp>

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

} // namespace loki::geodesy
