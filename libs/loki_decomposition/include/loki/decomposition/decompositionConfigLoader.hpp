#pragma once

#include "loki/decomposition/decompositionConfig.hpp"

#include <nlohmann/json.hpp>

#include <filesystem>

namespace loki {

/**
 * @brief Reads the configuration of the decomposition program from a JSON file.
 *
 * Shared sections are parsed by ConfigLoader::loadBase(); this class adds
 * the "decomposition" section and the decomposition flags of the "plots" section.
 */
class DecompositionConfigLoader {
public:

    /**
     * @brief Loads a complete DecompositionAppConfig from jsonPath.
     * @throws FileNotFoundException, ParseException, ConfigException.
     */
    static DecompositionAppConfig load(const std::filesystem::path& jsonPath);

    /// Parses the "decomposition" JSON section.
    static DecompositionConfig parse(const nlohmann::json& j);

    /// Parses the decomposition flags of the "plots" JSON section.
    static DecompositionPlotConfig parsePlots(const nlohmann::json& j);
};

} // namespace loki
