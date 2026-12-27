#include "loki/geodesy/helmertConfigLoader.hpp"

#include "geodesyJson.hpp"

#include "loki/core/configLoader.hpp"
#include "loki/core/exceptions.hpp"

#include <array>
#include <string>

using namespace loki;

namespace loki {

namespace {

/// Section "source" or "target".
HelmertSystemConfig parseSystem(const nlohmann::json& j, const std::string& name)
{
    using namespace geodesyjson;
    const std::string key = "helmert." + name;
    if (!j.contains(name)) {
        throw ConfigException("ConfigLoader: " + key + " section is required.");
    }
    const nlohmann::json& s = j[name];
    HelmertSystemConfig   c;
    c.input.pointNames     = true;
    c.input.file           = s.value("file", "");
    c.input.delimiter      = s.value("delimiter", c.input.delimiter);
    c.input.coordSystem    = s.value("coord_system", c.input.coordSystem);
    c.input.accuracyFormat = s.value("accuracy_format", c.input.accuracyFormat);
    c.ellipsoid            = s.value("ellipsoid", c.ellipsoid);
    c.lengthUnit           = s.value("length_unit", c.lengthUnit);
    c.angleUnit            = s.value("angle_unit", c.angleUnit);
    if (c.input.file.empty()) {
        throw ConfigException("ConfigLoader: " + key + ".file must not be empty.");
    }
    requireOneOf(key + ".coord_system", c.input.coordSystem, {"ecef", "geod"});
    requireOneOf(key + ".accuracy_format", c.input.accuracyFormat,
                 {"covariance", "sigma_correlation"});
    requireEllipsoid(key + ".ellipsoid", c.ellipsoid);
    requireOneOf(key + ".length_unit", c.lengthUnit, {"m", "cm", "mm"});
    requireOneOf(key + ".angle_unit", c.angleUnit, {"deg", "arcsec", "length"});
    return c;
}

} // namespace

HelmertAppConfig HelmertConfigLoader::load(const std::filesystem::path& jsonPath)
{
    HelmertAppConfig cfg;
    const nlohmann::json j = ConfigLoader::loadBase(jsonPath, cfg);
    cfg.helmert = parse(j.value("helmert", nlohmann::json::object()));
    return cfg;
}

HelmertConfig HelmertConfigLoader::parse(const nlohmann::json& j)
{
    using namespace geodesyjson;
    HelmertConfig cfg;
    cfg.source = parseSystem(j, "source");
    cfg.target = parseSystem(j, "target");
    cfg.model  = j.value("model", cfg.model);
    requireOneOf("helmert.model", cfg.model,
                 {"similarity_3d", "congruent_2d", "similarity_2d", "affine_2d"});
    if (cfg.model != "similarity_3d") {
        cfg.source.input.stateSize = 2;
        cfg.target.input.stateSize = 2;
    }

    const nlohmann::json estimate = j.value("estimate", nlohmann::json::object());
    const std::array     names{"tx", "ty", "tz", "rx", "ry", "rz", "scale"};
    bool                 any = false;
    for (std::size_t i = 0; i < names.size(); ++i) {
        cfg.estimated[i] = estimate.value(names[i], cfg.estimated[i]);
        any              = any || cfg.estimated[i];
    }
    if (!any) {
        throw ConfigException("ConfigLoader: helmert.estimate must switch on at least one "
                              "parameter.");
    }
    cfg.rotationConvention = j.value("rotation_convention", cfg.rotationConvention);
    cfg.planeAxes          = j.value("plane_axes", cfg.planeAxes);
    cfg.variance           = j.value("variance", cfg.variance);
    cfg.outliers           = j.value("outliers", cfg.outliers);
    cfg.significance       = j.value("significance", cfg.significance);
    requireOneOf("helmert.rotation_convention", cfg.rotationConvention,
                 {"position_vector", "coordinate_frame"});
    requireOneOf("helmert.plane_axes", cfg.planeAxes, {"en", "yx"});
    requireOneOf("helmert.variance", cfg.variance, {"a_posteriori", "a_priori"});
    requireOneOf("helmert.outliers", cfg.outliers, {"report", "remove"});
    if (!(cfg.significance > 0.0 && cfg.significance < 1.0)) {
        throw ConfigException("ConfigLoader: helmert.significance must be in (0, 1).");
    }
    return cfg;
}

} // namespace loki
