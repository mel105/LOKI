#pragma once

#include "loki/spatial/spatialConfig.hpp"

#include <nlohmann/json.hpp>

#include <filesystem>

namespace loki {

/**
 * @brief Reads the configuration of the spatial program from a JSON file.
 *
 * Shared sections are parsed by ConfigLoader::loadBase(); this class adds
 * the "spatial" section and the spatial flags of the "plots" section.
 */
class SpatialConfigLoader {
public:

    /**
     * @brief Loads a complete SpatialAppConfig from jsonPath.
     * @throws FileNotFoundException, ParseException, ConfigException.
     */
    static SpatialAppConfig load(const std::filesystem::path& jsonPath);

    /// Parses the "spatial" JSON section.
    static SpatialConfig parse(const nlohmann::json& j);

    /// Parses the spatial flags of the "plots" JSON section.
    static SpatialPlotConfig parsePlots(const nlohmann::json& j);
};

} // namespace loki
