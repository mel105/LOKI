#include "loki/geodesy/transformConfigLoader.hpp"

#include "geodesyJson.hpp"

#include "loki/core/configLoader.hpp"
#include "loki/core/exceptions.hpp"

#include <string>

using namespace loki;

namespace loki {

namespace {

constexpr int MIN_SAMPLES = 100;

} // namespace

TransformAppConfig TransformConfigLoader::load(const std::filesystem::path& jsonPath)
{
    TransformAppConfig cfg;
    const nlohmann::json j = ConfigLoader::loadBase(jsonPath, cfg);
    cfg.transform = parse(j.value("transform", nlohmann::json::object()));
    return cfg;
}

TransformConfig TransformConfigLoader::parse(const nlohmann::json& j)
{
    using namespace geodesyjson;
    TransformConfig cfg;

    if (!j.contains("input")) {
        throw ConfigException("ConfigLoader: transform.input section is required.");
    }
    const nlohmann::json& in = j["input"];
    cfg.input.file           = in.value("file", "");
    cfg.input.delimiter      = in.value("delimiter", cfg.input.delimiter);
    cfg.input.coordSystem    = in.value("coord_system", cfg.input.coordSystem);
    cfg.input.accuracyFormat = in.value("accuracy_format", cfg.input.accuracyFormat);
    cfg.lengthUnit           = in.value("length_unit", cfg.lengthUnit);
    cfg.angleUnit            = in.value("angle_unit", cfg.angleUnit);
    cfg.input.stateSize      = in.value("state_size", cfg.input.stateSize);
    if (cfg.input.stateSize != 3 && cfg.input.stateSize != 6) {
        throw ConfigException("ConfigLoader: transform.input.state_size must be 3 or 6, got "
                              + std::to_string(cfg.input.stateSize) + ".");
    }
    if (cfg.input.file.empty()) {
        throw ConfigException("ConfigLoader: transform.input.file must not be empty.");
    }
    requireSystem("transform.input.coord_system", cfg.input.coordSystem);
    requireOneOf("transform.input.accuracy_format", cfg.input.accuracyFormat,
                 {"covariance", "sigma_correlation"});
    requireOneOf("transform.input.length_unit", cfg.lengthUnit, {"m", "cm", "mm"});
    requireOneOf("transform.input.angle_unit", cfg.angleUnit, {"deg", "arcsec", "length"});

    cfg.outputSystem = j.value("output_system", cfg.outputSystem);
    requireSystem("transform.output_system", cfg.outputSystem);
    cfg.ellipsoid = j.value("ellipsoid", cfg.ellipsoid);
    requireEllipsoid("transform.ellipsoid", cfg.ellipsoid);
    cfg.refBody = j.value("ref_body", cfg.refBody);
    requireOneOf("transform.ref_body", cfg.refBody, {"ellipsoid", "sphere"});

    if (j.contains("enu_origin")) {
        cfg.enuOrigin = parseEnuOrigin("transform.enu_origin", j["enu_origin"]);
    } else if (cfg.outputSystem == "enu" || cfg.input.coordSystem == "enu") {
        throw ConfigException("ConfigLoader: transform.enu_origin is required for the ENU system.");
    }

    cfg.confidenceLevel = j.value("confidence_level", cfg.confidenceLevel);
    if (!(cfg.confidenceLevel > 0.0 && cfg.confidenceLevel < 1.0)) {
        throw ConfigException("ConfigLoader: transform.confidence_level must be in (0, 1).");
    }

    if (j.contains("monte_carlo")) {
        const nlohmann::json& mc = j["monte_carlo"];
        cfg.mcPoints       = mc.value("points", cfg.mcPoints);
        cfg.mcSamples      = mc.value("samples", cfg.mcSamples);
        cfg.mcSeed         = mc.value("seed", cfg.mcSeed);
        cfg.mcSignificance = mc.value("significance", cfg.mcSignificance);
    }
    if (cfg.mcSamples < MIN_SAMPLES) {
        throw ConfigException("ConfigLoader: transform.monte_carlo.samples must be >= "
                              + std::to_string(MIN_SAMPLES) + ".");
    }
    if (!(cfg.mcSignificance > 0.0 && cfg.mcSignificance < 1.0)) {
        throw ConfigException("ConfigLoader: transform.monte_carlo.significance must be in (0, 1).");
    }
    if (cfg.mcPoints < 0) {
        throw ConfigException("ConfigLoader: transform.monte_carlo.points must be >= 0.");
    }
    return cfg;
}

} // namespace loki
