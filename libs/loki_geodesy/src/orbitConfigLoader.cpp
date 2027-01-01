#include "loki/geodesy/orbitConfigLoader.hpp"

#include "geodesyJson.hpp"

#include "loki/core/configLoader.hpp"
#include "loki/core/exceptions.hpp"
#include "loki/geodesy/skyConfigLoader.hpp"
#include "loki/geodesy/timeZone.hpp"

using namespace loki;

namespace loki {

OrbitAppConfig OrbitConfigLoader::load(const std::filesystem::path& jsonPath)
{
    OrbitAppConfig       cfg;
    const nlohmann::json j = ConfigLoader::loadBase(jsonPath, cfg);
    cfg.orbit = parse(j.value("orbit", nlohmann::json::object()));
    return cfg;
}

OrbitConfig OrbitConfigLoader::parse(const nlohmann::json& j)
{
    using geodesyjson::requireOneOf;
    using geodesyjson::requireRange;
    constexpr int    MAX_DEGREE = 20;
    constexpr double MAX_HOURS = 24.0 * 366.0, MAX_STEP_MINUTES = 1440.0, MAX_SUNLIGHT = 100.0;
    const auto       section = [&j](const char* name) { return j.value(name, nlohmann::json::object()); };
    const auto       fail    = [](const std::string& text) { throw ConfigException("ConfigLoader: orbit." + text); };

    OrbitConfig c;
    c.task            = j.value("task", c.task);
    c.source          = j.value("source", c.source);
    c.file            = j.value("file", c.file);
    c.delimiter       = j.value("delimiter", c.delimiter);
    c.satellite       = j.value("satellite", c.satellite);
    c.epochScale      = j.value("epoch_scale", c.epochScale);
    c.frame           = j.value("frame", c.frame);
    c.anomaly         = j.value("anomaly", c.anomaly);
    c.timeZone        = j.value("time_zone", c.timeZone);
    c.minElevationDeg = j.value("min_elevation_deg", c.minElevationDeg);
    requireOneOf("orbit.task", c.task, {"orbit", "passes", "elements", "fit", "lagrange"});
    requireOneOf("orbit.source", c.source, {"tle", "elements", "state"});
    requireOneOf("orbit.epoch_scale", c.epochScale, {"utc", "ut1", "tai", "tt", "gps", "local"});
    requireOneOf("orbit.frame", c.frame, {"gcrs", "ecef"});
    requireOneOf("orbit.anomaly", c.anomaly, {"mean", "true", "eccentric"});
    requireRange("orbit.min_elevation_deg", c.minElevationDeg, 0.0, 89.0);
    if (c.file.empty()) fail("file must not be empty.");
    if (c.delimiter.size() != 1) fail("delimiter must be one character.");
    static_cast<void>(geodesy::TimeZone(c.timeZone));       // throws for an unknown zone

    const nlohmann::json forces = section("forces");
    c.forces.gravityDegree      = forces.value("gravity_degree", c.forces.gravityDegree);
    c.forces.sun                = forces.value("sun", c.forces.sun);
    c.forces.moon               = forces.value("moon", c.forces.moon);
    if (c.forces.gravityDegree < 0 || c.forces.gravityDegree > MAX_DEGREE) fail("forces.gravity_degree must be 0 - 20.");

    c.forces.sunlight = forces.value("sunlight_m2_kg", c.forces.sunlight);
    requireRange("orbit.forces.sunlight_m2_kg", c.forces.sunlight, 0.0, MAX_SUNLIGHT);

    const nlohmann::json fit = section("fit");
    c.fit.estimateSunlight   = fit.value("estimate_sunlight", c.fit.estimateSunlight);
    c.fit.variance           = fit.value("variance", c.fit.variance);
    c.fit.outliers           = fit.value("outliers", c.fit.outliers);
    c.fit.significance       = fit.value("significance", c.fit.significance);
    requireOneOf("orbit.fit.variance", c.fit.variance, {"a_posteriori", "a_priori"});
    requireOneOf("orbit.fit.outliers", c.fit.outliers, {"report", "remove"});
    if (!(c.fit.significance > 0.0 && c.fit.significance < 1.0)) fail("fit.significance must be between 0 and 1.");

    c.lagrange.compare = section("lagrange").value("compare", c.lagrange.compare);

    const nlohmann::json interval = section("interval");
    c.interval.start              = interval.value("start", c.interval.start);
    c.interval.hours              = interval.value("hours", c.interval.hours);
    c.interval.stepMinutes        = interval.value("step_minutes", c.interval.stepMinutes);
    if (!(c.interval.hours > 0.0)) fail("interval.hours must be positive.");
    if (!(c.interval.stepMinutes > 0.0)) fail("interval.step_minutes must be positive.");
    requireRange("orbit.interval.hours", c.interval.hours, 0.0, MAX_HOURS);
    requireRange("orbit.interval.step_minutes", c.interval.stepMinutes, 0.0, MAX_STEP_MINUTES);
    c.site = SkyConfigLoader::parseSite(section("site"), "orbit");
    return c;
}

} // namespace loki
