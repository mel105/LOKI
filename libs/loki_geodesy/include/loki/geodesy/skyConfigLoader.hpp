#pragma once

#include "loki/geodesy/skyConfig.hpp"

#include <nlohmann/json.hpp>

#include <filesystem>
#include <string>

namespace loki {

/**
 * @brief Reads the configuration of loki_sky from a JSON file.
 */
class SkyConfigLoader {
public:

    /**
     * @brief Loads a complete SkyAppConfig from jsonPath.
     * @throws FileNotFoundException, ParseException, ConfigException.
     */
    static SkyAppConfig load(const std::filesystem::path& jsonPath);

    /// Parses the "sky" JSON section.
    static SkyConfig parse(const nlohmann::json& j);

    /// Parses the place of an observer, section is the name of the parent ("sky") for the messages.
    static SkySiteConfig parseSite(const nlohmann::json& j, const std::string& section);
};

} // namespace loki
