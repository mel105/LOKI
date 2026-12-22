#pragma once

#include "loki/geodesy/geodesyConfig.hpp"

#include <nlohmann/json.hpp>

#include <filesystem>

namespace loki {

/**
 * @brief Reads the configuration of the geodesy program from a JSON file.
 *
 * Shared sections are parsed by ConfigLoader::loadBase(); this class adds
 * the "geodesy" section and the geodesy flags of the "plots" section.
 */
class GeodesyConfigLoader {
public:

    /**
     * @brief Loads a complete GeodesyAppConfig from jsonPath.
     * @throws FileNotFoundException, ParseException, ConfigException.
     */
    static GeodesyAppConfig load(const std::filesystem::path& jsonPath);

    /// Parses the "geodesy" JSON section.
    static GeodesyConfig parse(const nlohmann::json& j);

    /// Parses the geodesy flags of the "plots" JSON section.
    static GeodesyPlotConfig parsePlots(const nlohmann::json& j);
};

} // namespace loki
