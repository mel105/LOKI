#pragma once

#include "loki/kalman/kalmanConfig.hpp"

#include <nlohmann/json.hpp>

#include <filesystem>

namespace loki {

/**
 * @brief Reads the configuration of the kalman program from a JSON file.
 *
 * Shared sections are parsed by ConfigLoader::loadBase(); this class adds
 * the "kalman" section and the kalman flags of the "plots" section.
 */
class KalmanConfigLoader {
public:

    /**
     * @brief Loads a complete KalmanAppConfig from jsonPath.
     * @throws FileNotFoundException, ParseException, ConfigException.
     */
    static KalmanAppConfig load(const std::filesystem::path& jsonPath);

    /// Parses the "kalman" JSON section.
    static KalmanConfig parse(const nlohmann::json& j);

    /// Parses the kalman flags of the "plots" JSON section.
    static KalmanPlotConfig parsePlots(const nlohmann::json& j);
};

} // namespace loki
