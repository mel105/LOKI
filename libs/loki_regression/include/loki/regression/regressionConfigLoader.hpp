#pragma once

#include "loki/regression/regressionConfig.hpp"

#include <nlohmann/json.hpp>

#include <filesystem>

namespace loki {

/**
 * @brief Reads the configuration of the regression program from a JSON file.
 *
 * Shared sections are parsed by ConfigLoader::loadBase(); this class adds
 * the "regression" section and the regression flags of the "plots" section.
 */
class RegressionConfigLoader {
public:

    /**
     * @brief Loads a complete RegressionAppConfig from jsonPath.
     * @throws FileNotFoundException, ParseException, ConfigException.
     */
    static RegressionAppConfig load(const std::filesystem::path& jsonPath);

    /// Parses the "regression" JSON section.
    static RegressionConfig parse(const nlohmann::json& j);

    /// Parses the regression flags of the "plots" JSON section.
    static RegressionPlotConfig parsePlots(const nlohmann::json& j);
};

} // namespace loki
