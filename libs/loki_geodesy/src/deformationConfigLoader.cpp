#include "loki/geodesy/deformationConfigLoader.hpp"

#include "geodesyJson.hpp"

#include "loki/core/configLoader.hpp"
#include "loki/core/exceptions.hpp"
#include "loki/geodesy/timeZone.hpp"

using namespace loki;

namespace loki {

namespace {

constexpr double EQUILATERAL_DEG = 60.0;

DeformationFileConfig parseFile(const nlohmann::json& j, const std::string& name)
{
    const std::string     key = "deformation." + name;
    const nlohmann::json  s   = j.value(name, nlohmann::json::object());
    DeformationFileConfig c;
    c.file      = s.value("file", c.file);
    c.delimiter = s.value("delimiter", c.delimiter);
    if (c.file.empty()) throw ConfigException("ConfigLoader: " + key + ".file must not be empty.");
    if (c.delimiter.size() != 1) {
        throw ConfigException("ConfigLoader: " + key + ".delimiter must be one character.");
    }
    return c;
}

constexpr int MIN_MAP = 5, MAX_MAP = 500;

MiningConfig parseMining(const nlohmann::json& j)
{
    constexpr double      MAX_MARGIN = 10.0;
    constexpr std::size_t MAX_DATES  = 12;
    const std::string     key        = "ConfigLoader: deformation.mining.";
    MiningConfig          c;
    c.file             = j.value("file", c.file);
    c.pointsFile       = j.value("points_file", c.pointsFile);
    c.delimiter        = j.value("delimiter", c.delimiter);
    c.subsidenceFactor = j.value("subsidence_factor", c.subsidenceFactor);
    c.tanBeta          = j.value("tan_beta", c.tanBeta);
    c.horizontalFactor = j.value("horizontal_factor", c.horizontalFactor);
    c.timeRate         = j.value("time_rate", c.timeRate);
    c.dates            = j.value("dates", c.dates);
    c.mapPoints        = j.value("map_points", c.mapPoints);
    c.mapMargin        = j.value("map_margin", c.mapMargin);
    if (c.file.empty()) throw ConfigException(key + "file must not be empty.");
    if (c.delimiter.size() != 1) throw ConfigException(key + "delimiter must be one character.");
    if (!(c.subsidenceFactor > 0.0 && c.subsidenceFactor <= 1.0)) {
        throw ConfigException(key + "subsidence_factor must be in (0, 1].");
    }
    if (!(c.tanBeta > 0.0)) throw ConfigException(key + "tan_beta must be positive.");
    if (!(c.horizontalFactor >= 0.0)) throw ConfigException(key + "horizontal_factor must not be negative.");
    if (!(c.timeRate >= 0.0)) throw ConfigException(key + "time_rate must not be negative.");
    if (c.dates.size() > MAX_DATES) throw ConfigException(key + "dates can have at most 12 items.");
    if (c.mapPoints < MIN_MAP || c.mapPoints > MAX_MAP) {
        throw ConfigException(key + "map_points must be in [5, 500].");
    }
    if (!(c.mapMargin >= 0.0 && c.mapMargin <= MAX_MARGIN)) {
        throw ConfigException(key + "map_margin must be in [0, 10].");
    }
    return c;
}

PlateConfig parsePlate(const nlohmann::json& j)
{
    const std::string key = "ConfigLoader: deformation.plate.";
    PlateConfig       c;
    c.file             = j.value("file", c.file);
    c.delimiter        = j.value("delimiter", c.delimiter);
    c.velocitySigmaMm  = j.value("velocity_sigma_mm", c.velocitySigmaMm);
    c.addedSigmaMm     = j.value("added_sigma_mm", c.addedSigmaMm);
    c.originRate       = j.value("estimate_origin_rate", c.originRate);
    c.variance         = j.value("variance", c.variance);
    c.outliers         = j.value("outliers", c.outliers);
    c.excludedStations = j.value("excluded_stations", c.excludedStations);
    if (c.file.empty()) throw ConfigException(key + "file must not be empty.");
    if (c.delimiter.size() != 1) throw ConfigException(key + "delimiter must be one character.");
    if (!(c.velocitySigmaMm > 0.0)) throw ConfigException(key + "velocity_sigma_mm must be positive.");
    if (!(c.addedSigmaMm >= 0.0)) throw ConfigException(key + "added_sigma_mm must not be negative.");
    geodesyjson::requireOneOf("deformation.plate.variance", c.variance, {"a_posteriori", "a_priori"});
    geodesyjson::requireOneOf("deformation.plate.outliers", c.outliers, {"report", "remove"});
    return c;
}

TideConfig parseTide(const nlohmann::json& j)
{
    constexpr double  MAX_DAYS = 400.0, MAX_STEP_MINUTES = 1440.0;
    const std::string key = "ConfigLoader: deformation.tide.";
    TideConfig        c;
    c.file        = j.value("file", c.file);
    c.delimiter   = j.value("delimiter", c.delimiter);
    c.oceanFile   = j.value("ocean_file", c.oceanFile);
    c.timeZone    = j.value("time_zone", c.timeZone);
    c.start       = j.value("start", c.start);
    c.days        = j.value("days", c.days);
    c.stepMinutes = j.value("step_minutes", c.stepMinutes);
    c.permanent   = j.value("permanent", c.permanent);
    if (c.file.empty()) throw ConfigException(key + "file must not be empty.");
    if (c.start.empty()) throw ConfigException(key + "start must not be empty, for example \"2027-01-15 00:00\".");
    if (c.delimiter.size() != 1) throw ConfigException(key + "delimiter must be one character.");
    if (!(c.days > 0.0 && c.days <= MAX_DAYS)) throw ConfigException(key + "days must be in (0, 400].");
    if (!(c.stepMinutes > 0.0 && c.stepMinutes <= MAX_STEP_MINUTES)) {
        throw ConfigException(key + "step_minutes must be in (0, 1440].");
    }
    if (c.stepMinutes > c.days * MAX_STEP_MINUTES) throw ConfigException(key + "step_minutes is longer than days.");
    geodesyjson::requireOneOf("deformation.tide.permanent", c.permanent, {"include", "remove"});
    static_cast<void>(geodesy::TimeZone(c.timeZone));       // throws for an unknown zone
    return c;
}

CrustLoadConfig parseLoad(const nlohmann::json& j)
{
    constexpr double MAX_MARGIN = 20.0;
    CrustLoadConfig  c;
    c.file        = j.value("file", c.file);
    c.pointsFile  = j.value("points_file", c.pointsFile);
    c.crustFile   = j.value("crust_file", c.crustFile);
    c.delimiter   = j.value("delimiter", c.delimiter);
    c.coordinates = j.value("coordinates", c.coordinates);
    c.density     = j.value("density", c.density);
    c.mapPoints   = j.value("map_points", c.mapPoints);
    c.mapMargin   = j.value("map_margin", c.mapMargin);
    if (c.file.empty()) throw ConfigException("ConfigLoader: deformation.load.file must not be empty.");
    if (c.delimiter.size() != 1) {
        throw ConfigException("ConfigLoader: deformation.load.delimiter must be one character.");
    }
    geodesyjson::requireOneOf("deformation.load.coordinates", c.coordinates, {"plane", "geodetic"});
    if (!(c.density > 0.0)) throw ConfigException("ConfigLoader: deformation.load.density must be positive.");
    if (c.mapPoints < MIN_MAP || c.mapPoints > MAX_MAP) {
        throw ConfigException("ConfigLoader: deformation.load.map_points must be in [5, 500].");
    }
    if (!(c.mapMargin >= 0.0 && c.mapMargin <= MAX_MARGIN)) {
        throw ConfigException("ConfigLoader: deformation.load.map_margin must be in [0, 20].");
    }
    return c;
}

void requireShare(const std::string& key, double value)
{
    if (!(value > 0.0 && value < 1.0)) {
        throw ConfigException("ConfigLoader: deformation." + key + " must be in (0, 1).");
    }
}

} // namespace

DeformationAppConfig DeformationConfigLoader::load(const std::filesystem::path& jsonPath)
{
    DeformationAppConfig cfg;
    const nlohmann::json j = ConfigLoader::loadBase(jsonPath, cfg);
    cfg.deformation = parse(j.value("deformation", nlohmann::json::object()));
    return cfg;
}

DeformationConfig DeformationConfigLoader::parse(const nlohmann::json& j)
{
    DeformationConfig cfg;
    cfg.task                = j.value("task", cfg.task);
    cfg.planeAxes           = j.value("plane_axes", cfg.planeAxes);
    geodesyjson::requireOneOf("deformation.task", cfg.task, {"epochs", "load", "mining", "plate", "tide"});
    geodesyjson::requireOneOf("deformation.plane_axes", cfg.planeAxes, {"en", "yx"});
    if (cfg.task == "load") {
        cfg.load = parseLoad(j.value("load", nlohmann::json::object()));
        return cfg;
    }
    if (cfg.task == "mining") {
        cfg.mining = parseMining(j.value("mining", nlohmann::json::object()));
        return cfg;
    }
    if (cfg.task == "tide") {
        cfg.tide = parseTide(j.value("tide", nlohmann::json::object()));
        return cfg;
    }
    cfg.significance        = j.value("significance", cfg.significance);
    cfg.confidenceLevel     = j.value("confidence_level", cfg.confidenceLevel);
    requireShare("significance", cfg.significance);
    requireShare("confidence_level", cfg.confidenceLevel);
    if (cfg.task == "plate") {
        cfg.plate = parsePlate(j.value("plate", nlohmann::json::object()));
        return cfg;
    }
    cfg.epoch1              = parseFile(j, "epoch1");
    cfg.epoch2              = parseFile(j, "epoch2");
    cfg.datum               = j.value("datum", cfg.datum);
    cfg.referencePoints     = j.value("reference_points", cfg.referencePoints);
    cfg.power               = j.value("power", cfg.power);
    cfg.degreesOfFreedom    = j.value("degrees_of_freedom", cfg.degreesOfFreedom);
    cfg.minTriangleAngleDeg = j.value("min_triangle_angle_deg", cfg.minTriangleAngleDeg);
    geodesyjson::requireOneOf("deformation.datum", cfg.datum, {"given", "shift", "rigid", "similarity"});
    requireShare("power", cfg.power);
    if (!(cfg.power > cfg.significance)) {
        throw ConfigException("ConfigLoader: deformation.power must be larger than significance.");
    }
    if (cfg.degreesOfFreedom < 0) {
        throw ConfigException("ConfigLoader: deformation.degrees_of_freedom must not be negative.");
    }
    if (!(cfg.minTriangleAngleDeg >= 0.0 && cfg.minTriangleAngleDeg < EQUILATERAL_DEG)) {
        throw ConfigException("ConfigLoader: deformation.min_triangle_angle_deg must be in [0, 60).");
    }
    return cfg;
}

} // namespace loki
