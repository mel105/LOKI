#pragma once

#include "loki/geodesy/networkConfig.hpp"

#include <nlohmann/json.hpp>

#include <filesystem>

namespace loki {

/**
 * @brief Reads the configuration of loki_network from a JSON file.
 */
class NetworkConfigLoader {
public:

    /**
     * @brief Loads a complete NetworkAppConfig from jsonPath.
     * @throws FileNotFoundException, ParseException, ConfigException.
     */
    static NetworkAppConfig load(const std::filesystem::path& jsonPath);

    /// Parses the "network" JSON section.
    static NetworkConfig parse(const nlohmann::json& j);
};

} // namespace loki
