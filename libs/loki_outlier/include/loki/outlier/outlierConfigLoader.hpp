#pragma once

#include "loki/outlier/outlierConfig.hpp"

#include <nlohmann/json.hpp>

#include <filesystem>

namespace loki {

/**
 * @brief Reads the configuration of the outlier program from a JSON file.
 *
 * Shared sections are parsed by ConfigLoader::loadBase(); this class adds
 * the "outlier" section and the outlier flags of the "plots" section.
 */
class OutlierConfigLoader {
public:

    /**
     * @brief Loads a complete OutlierAppConfig from jsonPath.
     * @throws FileNotFoundException, ParseException, ConfigException.
     */
    static OutlierAppConfig load(const std::filesystem::path& jsonPath);

    /// Parses the "outlier" JSON section.
    static OutlierConfig parse(const nlohmann::json& j);

    /// Parses the outlier flags of the "plots" JSON section.
    static OutlierPlotConfig parsePlots(const nlohmann::json& j);
};

} // namespace loki
