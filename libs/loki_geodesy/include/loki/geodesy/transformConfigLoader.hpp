#pragma once

#include "loki/geodesy/transformConfig.hpp"

#include <nlohmann/json.hpp>

#include <filesystem>

namespace loki {

/**
 * @brief Reads the configuration of loki_transform from a JSON file.
 */
class TransformConfigLoader {
public:

    /**
     * @brief Loads a complete TransformAppConfig from jsonPath.
     * @throws FileNotFoundException, ParseException, ConfigException.
     */
    static TransformAppConfig load(const std::filesystem::path& jsonPath);

    /// Parses the "transform" JSON section.
    static TransformConfig parse(const nlohmann::json& j);
};

} // namespace loki
