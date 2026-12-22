#pragma once

#include "loki/arima/arimaConfig.hpp"

#include <nlohmann/json.hpp>

#include <filesystem>

namespace loki {

/**
 * @brief Reads the configuration of the arima program from a JSON file.
 *
 * Shared sections are parsed by ConfigLoader::loadBase(); this class adds
 * the "arima" section and the arima flags of the "plots" section.
 */
class ArimaConfigLoader {
public:

    /**
     * @brief Loads a complete ArimaAppConfig from jsonPath.
     * @throws FileNotFoundException, ParseException, ConfigException.
     */
    static ArimaAppConfig load(const std::filesystem::path& jsonPath);

    /// Parses the "arima" JSON section.
    static ArimaConfig parse(const nlohmann::json& j);

    /// Parses the arima flags of the "plots" JSON section.
    static ArimaPlotConfig parsePlots(const nlohmann::json& j);
};

} // namespace loki
