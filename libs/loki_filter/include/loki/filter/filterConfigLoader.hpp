#pragma once

#include "loki/filter/filterConfig.hpp"

#include <nlohmann/json.hpp>

#include <filesystem>

namespace loki {

/**
 * @brief Reads the configuration of the filter program from a JSON file.
 *
 * Shared sections are parsed by ConfigLoader::loadBase(); this class adds
 * the "filter" section and the filter flags of the "plots" section.
 */
class FilterConfigLoader {
public:

    /**
     * @brief Loads a complete FilterAppConfig from jsonPath.
     * @throws FileNotFoundException, ParseException, ConfigException.
     */
    static FilterAppConfig load(const std::filesystem::path& jsonPath);

    /// Parses the "filter" JSON section.
    static FilterConfig parse(const nlohmann::json& j);

    /// Parses the filter flags of the "plots" JSON section.
    static FilterPlotConfig parsePlots(const nlohmann::json& j);
};

} // namespace loki
