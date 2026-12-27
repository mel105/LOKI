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

namespace {

constexpr int MIN_LINE_POINTS = 2;
constexpr int MAX_LINE_POINTS = 100000;

} // namespace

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

    cfg.task = j.value("task", cfg.task);
    if (cfg.task == "transform" || cfg.task == "monte_carlo") {
        throw ConfigException(
            "ConfigLoader: geodesy.task '" + cfg.task + "' has moved to the program "
            "loki_transform (config/transform.json, tile Transform in LOKI Studio).");
    }
    if (cfg.task == "distance") cfg.task = "inverse";                 // name in older configs
    geodesyjson::requireOneOf("geodesy.task", cfg.task,
                              {"inverse", "direct", "line", "polygon"});

    cfg.ellipsoid = j.value("ellipsoid", cfg.ellipsoid);
    geodesyjson::requireEllipsoid("geodesy.ellipsoid", cfg.ellipsoid);

    cfg.distanceMethod = j.value("distance_method", cfg.distanceMethod);
    if (cfg.distanceMethod == "vincenty") {
        LOKI_INFO("ConfigLoader: geodesy.distance_method \"vincenty\" was replaced by the more "
                  "accurate \"karney\".");
        cfg.distanceMethod = "karney";
    }
    geodesyjson::requireOneOf("geodesy.distance_method", cfg.distanceMethod,
                              {"karney", "haversine"});

    cfg.confidenceLevel = j.value("confidence_level", cfg.confidenceLevel);
    if (!(cfg.confidenceLevel > 0.0 && cfg.confidenceLevel < 1.0)) {
        throw ConfigException("ConfigLoader: geodesy.confidence_level must be in (0, 1).");
    }

    if (j.contains("line")) cfg.linePoints = j["line"].value("points", cfg.linePoints);
    if (cfg.linePoints < MIN_LINE_POINTS || cfg.linePoints > MAX_LINE_POINTS) {
        throw ConfigException("ConfigLoader: geodesy.line.points must be between "
                              + std::to_string(MIN_LINE_POINTS) + " and "
                              + std::to_string(MAX_LINE_POINTS) + ".");
    }
    if (j.contains("polygon")) cfg.polygonPlane = j["polygon"].value("plane", cfg.polygonPlane);
    geodesyjson::requireOneOf("geodesy.polygon.plane", cfg.polygonPlane,
                              {"none", "utm", "laea", "jtsk_sk", "jtsk_sk03", "jtsk_cz"});
    if (cfg.task == "polygon" && cfg.polygonPlane.starts_with("jtsk") && cfg.ellipsoid != "GRS80"
        && cfg.ellipsoid != "GRS-80" && cfg.ellipsoid != "WGS84" && cfg.ellipsoid != "WGS-84") {
        throw ConfigException("ConfigLoader: S-JTSK is connected to ETRS89, geodesy.ellipsoid must "
                              "be GRS80 or WGS84.");
    }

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
        cfg.input.accuracyFormat = i.value("accuracy_format", cfg.input.accuracyFormat);
        cfg.lengthUnit           = i.value("length_unit", cfg.lengthUnit);
        cfg.angleUnit            = i.value("angle_unit", cfg.angleUnit);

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
        geodesyjson::requireOneOf("geodesy.input.accuracy_format", cfg.input.accuracyFormat,
                                  {"covariance", "sigma_correlation"});
        geodesyjson::requireOneOf("geodesy.input.length_unit", cfg.lengthUnit, {"m", "cm", "mm"});
        geodesyjson::requireOneOf("geodesy.input.angle_unit", cfg.angleUnit,
                                  {"deg", "arcsec", "length"});
        if (cfg.task == "direct") {
            if (cfg.input.stateSize != 3) {
                throw ConfigException("ConfigLoader: geodesy.input.state_size must be 3 for the "
                                      "task \"direct\".");
            }
            cfg.input.measurementColumns = 2;                         // azimuth, distance
        }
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
