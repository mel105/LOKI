#pragma once

#include "loki/stationarity/stationarityConfig.hpp"

#include <nlohmann/json.hpp>

#include <filesystem>

namespace loki {

/**
 * @brief Reads the configuration of the stationarity program from a JSON file.
 *
 * Shared sections are parsed by ConfigLoader::loadBase(); this class adds
 * the "stationarity" section.
 */
class StationarityConfigLoader {
public:

    /**
     * @brief Loads a complete StationarityAppConfig from jsonPath.
     * @throws FileNotFoundException, ParseException, ConfigException.
     */
    static StationarityAppConfig load(const std::filesystem::path& jsonPath);

    /// Parses the "stationarity" JSON section.
    static StationarityConfig parse(const nlohmann::json& j);
};

} // namespace loki
