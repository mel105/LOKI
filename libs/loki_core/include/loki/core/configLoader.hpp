#pragma once
#include <nlohmann/json.hpp>

#include "loki/core/config.hpp"

#include <filesystem>

namespace loki {

/**
 * @brief Loads and validates application configuration from a JSON file.
 *
 * All parsing is done via nlohmann::json. Missing optional keys fall back to
 * default values with a LOKI_WARNING. Missing required keys throw ConfigException.
 *
 * ### Workspace
 * The workspace root directory is taken from (first match wins):
 * 1. environment variable `LOKI_WORKSPACE`, if set and non-empty,
 * 2. key `workspace` in the JSON config.
 * If neither is present, ConfigException is thrown. A relative path is
 * resolved against the current working directory.
 *
 * ### Optional keys (all others)
 * Every other key has a documented default value. A warning is logged when
 * a key is absent and its default is applied.
 *
 * ### Path resolution
 * Paths inside `input` (file, files, scan_directory) are interpreted as
 * relative to `<workspace>/INPUT/` unless they are already absolute.
 *
 * Usage example:
 * @code
 *   AppConfig cfg = ConfigLoader::load("config/qc.json");
 *   Logger::initDefault(cfg.logDir, "loki_qc", cfg.output.logLevel);
 * @endcode
 */
class ConfigLoader {
public:

    /// Name of the environment variable that overrides the JSON 'workspace' key.
    static constexpr const char* WORKSPACE_ENV_VAR = "LOKI_WORKSPACE";

    /**
     * @brief Parses a JSON config file and returns a fully populated AppConfig.
     * @param jsonPath Path to the JSON configuration file.
     * @return Populated AppConfig with all paths resolved to absolute form.
     * @throws FileNotFoundException if jsonPath does not exist.
     * @throws ParseException if the file is not valid JSON.
     * @throws ConfigException if a required key is missing.
     */
    static AppConfig load(const std::filesystem::path& jsonPath);

    /**
     * @brief Reads jsonPath, fills the shared sections of cfg and returns the JSON root.
     *
     * Used by the module loaders (XxxConfigLoader::load) which then parse
     * their own sections from the returned JSON. cfg may be any struct
     * derived from AppConfig.
     *
     * @throws FileNotFoundException if jsonPath does not exist.
     * @throws ParseException if the file is not valid JSON.
     * @throws ConfigException if the workspace is not defined.
     */
    static nlohmann::json loadBase(const std::filesystem::path& jsonPath, AppConfig& cfg);

private:

    static InputConfig           _parseInput            (const nlohmann::json& j,
                                                         const std::filesystem::path& inputDir);
    static OutputConfig          _parseOutput           (const nlohmann::json& j);
    static PlotConfig            _parsePlots            (const nlohmann::json& j);
    static StatsConfig           _parseStats            (const nlohmann::json& j);
    static TimeFormat            _parseTimeFormat       (const std::string& s);
    static MergeStrategy         _parseMergeStrategy    (const std::string& s);

    /// Determines the workspace root from LOKI_WORKSPACE or the 'workspace' key.
    static std::filesystem::path _resolveWorkspace(const nlohmann::json& j,
                                                   const std::filesystem::path& jsonPath);
};

} // namespace loki
