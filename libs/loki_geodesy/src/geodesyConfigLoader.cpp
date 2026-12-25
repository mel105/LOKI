#include "loki/geodesy/geodesyConfigLoader.hpp"

#include "geodesyJson.hpp"

#include "loki/core/configLoader.hpp"
#include "loki/core/configUtils.hpp"
#include "loki/core/exceptions.hpp"
#include "loki/core/logger.hpp"

#include <nlohmann/json.hpp>

#include <filesystem>
#include <string>

using namespace loki;

namespace loki {

using json = nlohmann::json;
using configutil::getOrDefault;

// -----------------------------------------------------------------------------
//  GeodesyConfigLoader::load
// -----------------------------------------------------------------------------

GeodesyAppConfig GeodesyConfigLoader::load(const std::filesystem::path& jsonPath)
{
    GeodesyAppConfig cfg;
    const json j = ConfigLoader::loadBase(jsonPath, cfg);

    cfg.geodesy      = parse(j.value("geodesy", json::object()));
    cfg.geodesyPlots = parsePlots(j.value("plots", json::object()));

    return cfg;
}

// -----------------------------------------------------------------------------
//  GeodesyConfigLoader::parse
// -----------------------------------------------------------------------------

GeodesyConfig GeodesyConfigLoader::parse(const nlohmann::json& j)
{
    GeodesyConfig cfg;

    if (j.empty()) return cfg;

    const std::string task = j.value("task", "distance");
    if (task == "transform" || task == "monte_carlo") {
        throw ConfigException(
            "ConfigLoader: geodesy.task '" + task + "' has moved to the program loki_transform "
            "(config/transform.json, tile Transform in LOKI Studio).");
    }
    geodesyjson::requireOneOf("geodesy.task", task, {"distance"});

    cfg.ellipsoid = j.value("ellipsoid", "WGS84");
    geodesyjson::requireEllipsoid("geodesy.ellipsoid", cfg.ellipsoid);

    cfg.distanceMethod = j.value("distance_method", "vincenty");
    geodesyjson::requireOneOf("geodesy.distance_method", cfg.distanceMethod,
                              {"vincenty", "haversine"});

    if (j.contains("enu_origin")) {
        cfg.enuOrigin = geodesyjson::parseEnuOrigin("geodesy.enu_origin", j["enu_origin"]);
    }

    // Input section
    if (j.contains("input")) {
        const auto& i      = j["input"];
        cfg.input.file     = i.value("file",        "");
        cfg.input.delimiter= i.value("delimiter",   ";");
        cfg.input.coordSystem = i.value("coord_system", "ecef");
        cfg.input.stateSize   = i.value("state_size",   3);

        if (cfg.input.file.empty()) {
            throw ConfigException(
                "ConfigLoader: geodesy.input.file must not be empty.");
        }
        if (cfg.input.stateSize != 3 && cfg.input.stateSize != 6) {
            throw ConfigException(
                "ConfigLoader: geodesy.input.state_size must be 3 or 6, got "
                + std::to_string(cfg.input.stateSize) + ".");
        }
        geodesyjson::requireSystem("geodesy.input.coord_system", cfg.input.coordSystem);
    } else {
        throw ConfigException(
            "ConfigLoader: geodesy.input section is required for loki_geodesy.");
    }

    return cfg;
}

// -----------------------------------------------------------------------------
//  GeodesyConfigLoader::parsePlots
// -----------------------------------------------------------------------------

GeodesyPlotConfig GeodesyConfigLoader::parsePlots(const nlohmann::json& j)
{
    GeodesyPlotConfig cfg;

    if (j.contains("geod_distance_bar"))     cfg.geodDistanceBar     = j["geod_distance_bar"].get<bool>();

    return cfg;
}

} // namespace loki
