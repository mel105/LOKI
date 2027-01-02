#pragma once

#include <loki/gnss/ionoConfig.hpp>

#include <nlohmann/json.hpp>

#include <filesystem>

namespace loki {

/**
 * @brief Reads the configuration of loki_iono: sections "gnss" and "iono".
 */
class IonoConfigLoader {
public:
    /**
     * @brief Loads a complete IonoAppConfig from jsonPath.
     * @throws FileNotFoundException, ParseException, ConfigException.
     */
    static IonoAppConfig load(const std::filesystem::path& jsonPath);

    /// @brief Parses the section "iono"; relative paths start in the workspace.
    static IonoConfig parse(const nlohmann::json& j, const std::filesystem::path& workspace);

    /// @brief Parses the section "iono.map".
    static IonoMapConfig parseMap(const nlohmann::json& j, const std::filesystem::path& workspace);
};

} // namespace loki
