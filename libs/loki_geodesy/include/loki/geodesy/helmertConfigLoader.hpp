#pragma once

#include "loki/geodesy/helmertConfig.hpp"

#include <nlohmann/json.hpp>

#include <filesystem>

namespace loki {

/**
 * @brief Reads the configuration of loki_helmert from a JSON file.
 */
class HelmertConfigLoader {
public:

    /**
     * @brief Loads a complete HelmertAppConfig from jsonPath.
     * @throws FileNotFoundException, ParseException, ConfigException.
     */
    static HelmertAppConfig load(const std::filesystem::path& jsonPath);

    /// Parses the "helmert" JSON section.
    static HelmertConfig parse(const nlohmann::json& j);
};

} // namespace loki
