#pragma once

#include "loki/clustering/clusteringConfig.hpp"

#include <nlohmann/json.hpp>

#include <filesystem>

namespace loki {

/**
 * @brief Reads the configuration of the clustering program from a JSON file.
 *
 * Shared sections are parsed by ConfigLoader::loadBase(); this class adds
 * the "clustering" section and the clustering flags of the "plots" section.
 */
class ClusteringConfigLoader {
public:

    /**
     * @brief Loads a complete ClusteringAppConfig from jsonPath.
     * @throws FileNotFoundException, ParseException, ConfigException.
     */
    static ClusteringAppConfig load(const std::filesystem::path& jsonPath);

    /// Parses the "clustering" JSON section.
    static ClusteringConfig parse(const nlohmann::json& j);

    /// Parses the clustering flags of the "plots" JSON section.
    static ClusteringPlotConfig parsePlots(const nlohmann::json& j);
};

} // namespace loki
