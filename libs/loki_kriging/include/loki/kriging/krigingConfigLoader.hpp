#pragma once

#include "loki/kriging/krigingConfig.hpp"

#include <nlohmann/json.hpp>

#include <filesystem>

namespace loki {

/**
 * @brief Reads the configuration of the kriging program from a JSON file.
 *
 * Shared sections are parsed by ConfigLoader::loadBase(); this class adds
 * the "kriging" section and the kriging flags of the "plots" section.
 */
class KrigingConfigLoader {
public:

    /**
     * @brief Loads a complete KrigingAppConfig from jsonPath.
     * @throws FileNotFoundException, ParseException, ConfigException.
     */
    static KrigingAppConfig load(const std::filesystem::path& jsonPath);

    /// Parses the "kriging" JSON section.
    static KrigingConfig parse(const nlohmann::json& j);

    /// Parses the kriging flags of the "plots" JSON section.
    static KrigingPlotConfig parsePlots(const nlohmann::json& j);
};

} // namespace loki
