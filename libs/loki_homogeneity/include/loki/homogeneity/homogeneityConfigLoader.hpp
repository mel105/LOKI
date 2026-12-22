#pragma once

#include "loki/homogeneity/homogeneityConfig.hpp"

#include <nlohmann/json.hpp>

#include <filesystem>

namespace loki {

/**
 * @brief Reads the configuration of the homogeneity program from a JSON file.
 *
 * Shared sections are parsed by ConfigLoader::loadBase(); this class adds
 * the "homogeneity" section and the homogeneity flags of the "plots" section.
 */
class HomogeneityConfigLoader {
public:

    /**
     * @brief Loads a complete HomogeneityAppConfig from jsonPath.
     * @throws FileNotFoundException, ParseException, ConfigException.
     */
    static HomogeneityAppConfig load(const std::filesystem::path& jsonPath);

    /// Parses the "homogeneity" JSON section.
    static HomogeneityConfig parse(const nlohmann::json& j);

    /// Parses the homogeneity flags of the "plots" JSON section.
    static HomogeneityPlotConfig parsePlots(const nlohmann::json& j);
};

} // namespace loki
