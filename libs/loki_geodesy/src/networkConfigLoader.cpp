#include "loki/geodesy/networkConfigLoader.hpp"

#include "geodesyJson.hpp"

#include "loki/core/configLoader.hpp"
#include "loki/core/exceptions.hpp"

#include <cmath>
#include <string>

using namespace loki;

namespace loki {

namespace {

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

void requirePositive(const std::string& key, double value)
{
    if (!(value > 0.0) || !std::isfinite(value)) {
        throw ConfigException("ConfigLoader: " + key + " must be positive.");
    }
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
    if (!(cfg.significance > 0.0 && cfg.significance < 1.0)) {
        throw ConfigException("ConfigLoader: network.significance must be in (0, 1).");
    }
    return cfg;
}

} // namespace loki
