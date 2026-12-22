#pragma once

#include "loki/gnss/gnssConfig.hpp"

#include <nlohmann/json.hpp>

#include <filesystem>

namespace loki {

/**
 * @brief Reads the configuration of the gnss program from a JSON file.
 *
 * Shared sections are parsed by ConfigLoader::loadBase(); this class adds
 * the "gnss" section.
 */
class GnssConfigLoader {
public:

    /**
     * @brief Loads a complete GnssAppConfig from jsonPath.
     * @throws FileNotFoundException, ParseException, ConfigException.
     */
    static GnssAppConfig load(const std::filesystem::path& jsonPath);

    /// Parses the "gnss" JSON section.
    static GnssConfig parse(const nlohmann::json& j,
                             const std::filesystem::path& workspaceDir);
};

} // namespace loki
