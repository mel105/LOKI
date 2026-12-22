#pragma once

#include "loki/simulate/simulateConfig.hpp"

#include <nlohmann/json.hpp>

#include <filesystem>

namespace loki {

/**
 * @brief Reads the configuration of the simulate program from a JSON file.
 *
 * Shared sections are parsed by ConfigLoader::loadBase(); this class adds
 * the "simulate" section and the simulate flags of the "plots" section.
 */
class SimulateConfigLoader {
public:

    /**
     * @brief Loads a complete SimulateAppConfig from jsonPath.
     * @throws FileNotFoundException, ParseException, ConfigException.
     */
    static SimulateAppConfig load(const std::filesystem::path& jsonPath);

    /// Parses the "simulate" JSON section.
    static SimulateConfig parse(const nlohmann::json& j);

    /// Parses the simulate flags of the "plots" JSON section.
    static SimulatePlotConfig parsePlots(const nlohmann::json& j);
};

} // namespace loki
