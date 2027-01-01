#pragma once

#include "loki/geodesy/orbitConfig.hpp"

#include <nlohmann/json.hpp>

#include <filesystem>

namespace loki {

/**
 * @brief Reads the configuration of loki_orbit from a JSON file.
 */
class OrbitConfigLoader {
public:

    /**
     * @brief Loads a complete OrbitAppConfig from jsonPath.
     * @throws FileNotFoundException, ParseException, ConfigException.
     */
    static OrbitAppConfig load(const std::filesystem::path& jsonPath);

    /// Parses the "orbit" JSON section.
    static OrbitConfig parse(const nlohmann::json& j);
};

} // namespace loki
