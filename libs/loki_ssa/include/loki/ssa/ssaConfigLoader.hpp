#pragma once

#include "loki/ssa/ssaConfig.hpp"

#include <nlohmann/json.hpp>

#include <filesystem>

namespace loki {

/**
 * @brief Reads the configuration of the ssa program from a JSON file.
 *
 * Shared sections are parsed by ConfigLoader::loadBase(); this class adds
 * the "ssa" section and the ssa flags of the "plots" section.
 */
class SsaConfigLoader {
public:

    /**
     * @brief Loads a complete SsaAppConfig from jsonPath.
     * @throws FileNotFoundException, ParseException, ConfigException.
     */
    static SsaAppConfig load(const std::filesystem::path& jsonPath);

    /// Parses the "ssa" JSON section.
    static SsaConfig parse(const nlohmann::json& j);

    /// Parses the ssa flags of the "plots" JSON section.
    static SsaPlotConfig parsePlots(const nlohmann::json& j);
};

} // namespace loki
