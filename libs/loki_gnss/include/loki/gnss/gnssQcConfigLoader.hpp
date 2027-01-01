#pragma once

#include <loki/gnss/gnssQcConfig.hpp>

#include <nlohmann/json.hpp>

#include <filesystem>

namespace loki {

/**
 * @brief Reads the configuration of loki_gnss_qc: sections "gnss" and "gnss_qc".
 */
class GnssQcConfigLoader {
public:
    /**
     * @brief Loads a complete GnssQcAppConfig from jsonPath.
     * @throws FileNotFoundException, ParseException, ConfigException.
     */
    static GnssQcAppConfig load(const std::filesystem::path& jsonPath);

    /// @brief Parses the section "gnss_qc".
    static GnssQcConfig parse(const nlohmann::json& j);
};

} // namespace loki
