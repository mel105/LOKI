#pragma once

#include <loki/gnss/tropoConfig.hpp>

#include <nlohmann/json.hpp>

#include <filesystem>

namespace loki {

/**
 * @brief Loads the configuration of loki_tropo.
 */
class TropoConfigLoader {
public:
    /// @brief Loads and checks a JSON file. @throws ConfigException, IoException
    static TropoAppConfig load(const std::filesystem::path& jsonPath);

    /// @brief Reads the section "tropo"; paths are relative to the workspace.
    static TropoConfig parse(const nlohmann::json& j, const std::filesystem::path& workspace);
};

} // namespace loki
