#pragma once

#include "loki/geodesy/deformationConfig.hpp"

#include <nlohmann/json.hpp>

#include <filesystem>

namespace loki {

/**
 * @brief Reads the configuration of loki_deformation from a JSON file.
 */
class DeformationConfigLoader {
public:

    /**
     * @brief Loads a complete DeformationAppConfig from jsonPath.
     * @throws FileNotFoundException, ParseException, ConfigException.
     */
    static DeformationAppConfig load(const std::filesystem::path& jsonPath);

    /// Parses the "deformation" JSON section.
    static DeformationConfig parse(const nlohmann::json& j);
};

} // namespace loki
