#pragma once

#include "loki/spectral/spectralConfig.hpp"

#include <nlohmann/json.hpp>

#include <filesystem>

namespace loki {

/**
 * @brief Reads the configuration of the spectral program from a JSON file.
 *
 * Shared sections are parsed by ConfigLoader::loadBase(); this class adds
 * the "spectral" section and the spectral flags of the "plots" section.
 */
class SpectralConfigLoader {
public:

    /**
     * @brief Loads a complete SpectralAppConfig from jsonPath.
     * @throws FileNotFoundException, ParseException, ConfigException.
     */
    static SpectralAppConfig load(const std::filesystem::path& jsonPath);

    /// Parses the "spectral" JSON section.
    static SpectralConfig parse(const nlohmann::json& j);

    /// Parses the spectral flags of the "plots" JSON section.
    static SpectralPlotConfig parsePlots(const nlohmann::json& j);
};

} // namespace loki
