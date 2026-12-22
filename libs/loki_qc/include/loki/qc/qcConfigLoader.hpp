#pragma once

#include "loki/qc/qcConfig.hpp"

#include <nlohmann/json.hpp>

#include <filesystem>

namespace loki {

/**
 * @brief Reads the configuration of the qc program from a JSON file.
 *
 * Shared sections are parsed by ConfigLoader::loadBase(); this class adds
 * the "qc" section and the qc flags of the "plots" section.
 */
class QcConfigLoader {
public:

    /**
     * @brief Loads a complete QcAppConfig from jsonPath.
     * @throws FileNotFoundException, ParseException, ConfigException.
     */
    static QcAppConfig load(const std::filesystem::path& jsonPath);

    /// Parses the "qc" JSON section.
    static QcConfig parse(const nlohmann::json& j);

    /// Parses the qc flags of the "plots" JSON section.
    static QcPlotConfig parsePlots(const nlohmann::json& j);
};

} // namespace loki
