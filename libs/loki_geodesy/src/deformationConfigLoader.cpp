#include "loki/geodesy/deformationConfigLoader.hpp"

#include "geodesyJson.hpp"

#include "loki/core/configLoader.hpp"
#include "loki/core/exceptions.hpp"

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
    cfg.epoch1              = parseFile(j, "epoch1");
    cfg.epoch2              = parseFile(j, "epoch2");
    cfg.planeAxes           = j.value("plane_axes", cfg.planeAxes);
    cfg.datum               = j.value("datum", cfg.datum);
    cfg.referencePoints     = j.value("reference_points", cfg.referencePoints);
    cfg.significance        = j.value("significance", cfg.significance);
    cfg.power               = j.value("power", cfg.power);
    cfg.confidenceLevel     = j.value("confidence_level", cfg.confidenceLevel);
    cfg.degreesOfFreedom    = j.value("degrees_of_freedom", cfg.degreesOfFreedom);
    cfg.minTriangleAngleDeg = j.value("min_triangle_angle_deg", cfg.minTriangleAngleDeg);
    geodesyjson::requireOneOf("deformation.plane_axes", cfg.planeAxes, {"en", "yx"});
    geodesyjson::requireOneOf("deformation.datum", cfg.datum, {"given", "shift", "rigid", "similarity"});
    requireShare("significance", cfg.significance);
    requireShare("power", cfg.power);
    requireShare("confidence_level", cfg.confidenceLevel);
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
