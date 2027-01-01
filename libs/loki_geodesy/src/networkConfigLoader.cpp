#include "loki/geodesy/networkConfigLoader.hpp"

#include "geodesyJson.hpp"

#include "loki/core/configLoader.hpp"
#include "loki/core/exceptions.hpp"

#include <cmath>
#include <string>

using namespace loki;

namespace loki {

namespace {

constexpr int    UTM_ZONES      = 60;
constexpr double MAX_REFRACTION = 5.0;      // close to the ground it can be far from 0.13

NetworkFileConfig parseFile(const nlohmann::json& j, const std::string& name)
{
    const std::string    key = "network." + name;
    const nlohmann::json s   = j.value(name, nlohmann::json::object());
    NetworkFileConfig    c;
    c.file      = s.value("file", c.file);
    c.delimiter = s.value("delimiter", c.delimiter);
    if (c.file.empty()) throw ConfigException("ConfigLoader: " + key + ".file must not be empty.");
    if (c.delimiter.size() != 1) {
        throw ConfigException("ConfigLoader: " + key + ".delimiter must be one character.");
    }
    return c;
}

void requireShare(const std::string& key, double value)
{
    if (!(value > 0.0 && value < 1.0)) {
        throw ConfigException("ConfigLoader: " + key + " must be in (0, 1).");
    }
}

void requirePositive(const std::string& key, double value)
{
    if (!(value > 0.0) || !std::isfinite(value)) {
        throw ConfigException("ConfigLoader: " + key + " must be positive.");
    }
}

/// Keys that the sections of horizontal networks and of networks in space share.
void parseSights(const nlohmann::json& j, const std::string& key, HorizontalNetworkConfig& c)
{
    c.angleUnit        = j.value("angle_unit", c.angleUnit);
    c.directionSigma   = j.value("direction_sigma", c.directionSigma);
    c.distanceSigmaMm  = j.value("distance_sigma_mm", c.distanceSigmaMm);
    c.distanceSigmaPpm = j.value("distance_sigma_ppm", c.distanceSigmaPpm);
    c.datum            = j.value("datum", c.datum);
    c.estimateScale    = j.value("estimate_scale", c.estimateScale);
    c.confidenceLevel  = j.value("confidence_level", c.confidenceLevel);
    c.power            = j.value("power", c.power);
    geodesyjson::requireOneOf(key + "angle_unit", c.angleUnit, {"gon", "deg"});
    geodesyjson::requireOneOf(key + "datum", c.datum, {"known", "free"});
    requirePositive(key + "direction_sigma", c.directionSigma);
    if (!(c.distanceSigmaMm >= 0.0 && c.distanceSigmaPpm >= 0.0
          && c.distanceSigmaMm + c.distanceSigmaPpm > 0.0)) {
        throw ConfigException("ConfigLoader: " + key + "distance_sigma_mm and distance_sigma_ppm "
                              "must not be negative and one of them must be positive.");
    }
    requireShare(key + "confidence_level", c.confidenceLevel);
    requireShare(key + "power", c.power);
}

SpatialNetworkConfig parseSpatial(const nlohmann::json& j)
{
    SpatialNetworkConfig c;
    const std::string    key = "network.spatial.";
    parseSights(j, key, c);
    c.coordinates        = j.value("coordinates", c.coordinates);
    c.utmZone            = j.value("utm_zone", c.utmZone);
    c.jtsk               = j.value("jtsk", c.jtsk);
    c.heights            = j.value("heights", c.heights);
    c.zenithSigma        = j.value("zenith_sigma", c.zenithSigma);
    c.heightSigmaMm      = j.value("height_sigma_mm", c.heightSigmaMm);
    c.refraction         = j.value("refraction", c.refraction);
    c.estimateRefraction = j.value("estimate_refraction", c.estimateRefraction);
    geodesyjson::requireOneOf(key + "coordinates", c.coordinates, {"local", "ecef", "geod", "utm", "jtsk"});
    geodesyjson::requireOneOf(key + "jtsk", c.jtsk, {"sk", "sk_jtsk03", "cz"});
    geodesyjson::requireOneOf(key + "heights", c.heights,
                              {"ellipsoidal", "bpv_sk", "bpv_cz", "evrf2007_sk"});
    if (c.utmZone == 0 || std::abs(c.utmZone) > UTM_ZONES) {
        throw ConfigException("ConfigLoader: " + key + "utm_zone must be 1 - 60, or negative for the "
                              "southern hemisphere.");
    }
    if (c.heights != "ellipsoidal" && (c.coordinates == "local" || c.coordinates == "ecef")) {
        throw ConfigException("ConfigLoader: " + key + "heights '" + c.heights + "' can be used only "
                              "with the coordinates geod, utm and jtsk.");
    }
    requirePositive(key + "zenith_sigma", c.zenithSigma);
    requirePositive(key + "height_sigma_mm", c.heightSigmaMm);
    if (!(std::abs(c.refraction) <= MAX_REFRACTION)) {
        throw ConfigException("ConfigLoader: " + key + "refraction must be between -5 and 5, usually "
                              "0.13.");
    }
    return c;
}

} // namespace

NetworkAppConfig NetworkConfigLoader::load(const std::filesystem::path& jsonPath)
{
    NetworkAppConfig cfg;
    const nlohmann::json j = ConfigLoader::loadBase(jsonPath, cfg);
    cfg.network = parse(j.value("network", nlohmann::json::object()));
    return cfg;
}

NetworkConfig NetworkConfigLoader::parse(const nlohmann::json& j)
{
    using namespace geodesyjson;
    NetworkConfig cfg;
    cfg.type         = j.value("type", cfg.type);
    requireOneOf("network.type", cfg.type, {"levelling", "horizontal", "spatial"});
    cfg.task         = j.value("task", cfg.task);
    requireOneOf("network.task", cfg.task, {"adjust", "plan"});
    if (cfg.isPlan() && cfg.type == "levelling") {
        throw ConfigException("ConfigLoader: network.task 'plan' needs network.type 'horizontal' or "
                              "'spatial'.");
    }
    parseSights(j.value("horizontal", nlohmann::json::object()), "network.horizontal.", cfg.horizontal);
    cfg.spatial      = parseSpatial(j.value("spatial", nlohmann::json::object()));
    cfg.points       = parseFile(j, "points");
    cfg.observations = parseFile(j, "observations");
    cfg.weights      = j.value("weights", cfg.weights);
    cfg.unitSigmaMm  = j.value("unit_sigma_mm", cfg.unitSigmaMm);
    cfg.closureLimit = j.value("closure_limit", cfg.closureLimit);
    cfg.planeAxes    = j.value("plane_axes", cfg.planeAxes);
    cfg.variance     = j.value("variance", cfg.variance);
    cfg.outliers     = j.value("outliers", cfg.outliers);
    cfg.significance = j.value("significance", cfg.significance);
    requireOneOf("network.weights", cfg.weights, {"length", "setups", "sigma"});
    requirePositive("network.unit_sigma_mm", cfg.unitSigmaMm);
    requirePositive("network.closure_limit", cfg.closureLimit);
    requireOneOf("network.plane_axes", cfg.planeAxes, {"en", "yx"});
    requireOneOf("network.variance", cfg.variance, {"a_posteriori", "a_priori"});
    requireOneOf("network.outliers", cfg.outliers, {"report", "remove"});
    requireShare("network.significance", cfg.significance);
    return cfg;
}

} // namespace loki
