#pragma once

#include "loki/evt/evtConfig.hpp"

#include <nlohmann/json.hpp>

#include <filesystem>

namespace loki {

/**
 * @brief Reads the configuration of the evt program from a JSON file.
 *
 * Shared sections are parsed by ConfigLoader::loadBase(); this class adds
 * the "evt" section and the evt flags of the "plots" section.
 */
class EvtConfigLoader {
public:

    /**
     * @brief Loads a complete EvtAppConfig from jsonPath.
     * @throws FileNotFoundException, ParseException, ConfigException.
     */
    static EvtAppConfig load(const std::filesystem::path& jsonPath);

    /// Parses the "evt" JSON section.
    static EvtConfig parse(const nlohmann::json& j);

    /// Parses the evt flags of the "plots" JSON section.
    static EvtPlotConfig parsePlots(const nlohmann::json& j);
};

} // namespace loki
