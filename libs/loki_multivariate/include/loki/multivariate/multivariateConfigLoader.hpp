#pragma once

#include "loki/multivariate/multivariateConfig.hpp"

#include <nlohmann/json.hpp>

#include <filesystem>

namespace loki {

/**
 * @brief Reads the configuration of the multivariate program from a JSON file.
 *
 * Shared sections are parsed by ConfigLoader::loadBase(); this class adds
 * the "multivariate" section and the multivariate flags of the "plots" section.
 */
class MultivariateConfigLoader {
public:

    /**
     * @brief Loads a complete MultivariateAppConfig from jsonPath.
     * @throws FileNotFoundException, ParseException, ConfigException.
     */
    static MultivariateAppConfig load(const std::filesystem::path& jsonPath);

    /// Parses the "multivariate" JSON section.
    static MultivariateConfig parse(const nlohmann::json& j,
                                     const std::filesystem::path& inputDir);

    /// Parses the multivariate flags of the "plots" JSON section.
    static MultivariatePlotConfig parsePlots(const nlohmann::json& j);
};

} // namespace loki
