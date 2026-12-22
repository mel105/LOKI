#pragma once

#include "loki/spline/splineConfig.hpp"

#include <nlohmann/json.hpp>

#include <filesystem>

namespace loki {

/**
 * @brief Reads the configuration of the spline program from a JSON file.
 *
 * Shared sections are parsed by ConfigLoader::loadBase(); this class adds
 * the "spline" section and the spline flags of the "plots" section.
 */
class SplineConfigLoader {
public:

    /**
     * @brief Loads a complete SplineAppConfig from jsonPath.
     * @throws FileNotFoundException, ParseException, ConfigException.
     */
    static SplineAppConfig load(const std::filesystem::path& jsonPath);

    /// Parses the "spline" JSON section.
    static SplineConfig parse(const nlohmann::json& j);

    /// Parses the spline flags of the "plots" JSON section.
    static SplinePlotConfig parsePlots(const nlohmann::json& j);
};

} // namespace loki
