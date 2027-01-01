#pragma once

#include "loki/geodesy/geodesyConfig.hpp"

#include <nlohmann/json.hpp>

#include <string>
#include <vector>

/**
 * @file geodesyJson.hpp
 * @brief Checks of JSON values shared by the config loaders of loki_geodesy (internal).
 *
 * `key` is the full path of the value in the config, used in the messages.
 */
namespace loki::geodesyjson {

/// Throws ConfigException unless value is one of valid.
void requireOneOf(const std::string& key, const std::string& value,
                  const std::vector<std::string>& valid);

/// Throws ConfigException unless value is in [low, high].
void requireRange(const std::string& key, double value, double low, double high);

/// Throws ConfigException unless value names a coordinate system that is not a projection.
void requireSystem(const std::string& key, const std::string& value);

/// Same as requireSystem(), map projections are accepted too.
void requireSystemOrProjection(const std::string& key, const std::string& value);

/// Throws ConfigException unless value names a reference ellipsoid.
void requireEllipsoid(const std::string& key, const std::string& value);

/// Reads lat, lon [deg] and h [m] of the ENU origin and checks their range.
GeodesyEnuOriginConfig parseEnuOrigin(const std::string& key, const nlohmann::json& j);

} // namespace loki::geodesyjson
