#pragma once

#include "loki/core/logger.hpp"

#include <nlohmann/json.hpp>

#include <filesystem>
#include <string>

namespace loki::configutil {

/**
 * @brief Returns j[key] converted to T, or defaultVal when the key is absent.
 *
 * Shared by ConfigLoader and every module XxxConfigLoader.
 *
 * @param j             JSON object to read from.
 * @param key           Key name.
 * @param defaultVal    Value returned when the key is missing.
 * @param warnIfMissing Log a warning when the default is applied.
 */
template<typename T>
T getOrDefault(const nlohmann::json& j, const std::string& key, const T& defaultVal,
               bool warnIfMissing = true)
{
    if (!j.contains(key)) {
        if (warnIfMissing) LOKI_WARNING("Config key '" + key + "' not found -- using default.");
        return defaultVal;
    }
    return j.at(key).get<T>();
}

/**
 * @brief Resolves raw against baseDir unless raw is already absolute.
 */
inline std::filesystem::path resolvePath(const std::string& raw,
                                         const std::filesystem::path& baseDir)
{
    const std::filesystem::path p(raw);
    return p.is_absolute() ? p : baseDir / p;
}

} // namespace loki::configutil
