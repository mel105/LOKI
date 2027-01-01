#include "loki/geodesy/skyConfigLoader.hpp"

#include "geodesyJson.hpp"

#include "loki/core/configLoader.hpp"
#include "loki/core/exceptions.hpp"
#include "loki/geodesy/timeZone.hpp"

#include <cmath>

using namespace loki;

namespace loki {

namespace {

const std::string KEY = "ConfigLoader: sky.";

void requireRange(const std::string& key, double value, double low, double high)
{
    if (!(value >= low && value <= high)) {
        throw ConfigException(KEY + key + " must be in [" + std::to_string(static_cast<int>(low)) + ", "
                              + std::to_string(static_cast<int>(high)) + "].");
    }
}

void requireDelimiter(const std::string& key, const std::string& value)
{
    if (value.size() != 1) throw ConfigException(KEY + key + ".delimiter must be one character.");
}

SkySiteConfig parseSite(const nlohmann::json& j)
{
    constexpr double LOWEST = -500.0, HIGHEST = 9000.0;     // m, the refraction needs the troposphere
    SkySiteConfig    c;
    c.name = j.value("name", c.name);
    c.lat  = j.value("lat", c.lat);
    c.lon  = j.value("lon", c.lon);
    c.h    = j.value("h", c.h);
    if (c.name.empty()) throw ConfigException(KEY + "site.name must not be empty.");
    requireRange("site.lat", c.lat, -90.0, 90.0);
    requireRange("site.lon", c.lon, -180.0, 360.0);
    requireRange("site.h", c.h, LOWEST, HIGHEST);
    return c;
}

SkyAtmosphereConfig parseAtmosphere(const nlohmann::json& j)
{
    SkyAtmosphereConfig c;
    c.pressureHpa  = j.value("pressure_hpa", c.pressureHpa);
    c.temperatureC = j.value("temperature_c", c.temperatureC);
    c.humidity     = j.value("humidity", c.humidity);
    requireRange("atmosphere.pressure_hpa", c.pressureHpa, 0.0, 1100.0);
    requireRange("atmosphere.temperature_c", c.temperatureC, -90.0, 60.0);
    requireRange("atmosphere.humidity", c.humidity, 0.0, 1.0);
    return c;
}

} // namespace

SkyAppConfig SkyConfigLoader::load(const std::filesystem::path& jsonPath)
{
    SkyAppConfig         cfg;
    const nlohmann::json j = ConfigLoader::loadBase(jsonPath, cfg);
    cfg.sky = parse(j.value("sky", nlohmann::json::object()));
    return cfg;
}

SkyConfig SkyConfigLoader::parse(const nlohmann::json& j)
{
    constexpr double MAX_DUT1 = 0.9;
    const auto       section  = [&j](const char* name) { return j.value(name, nlohmann::json::object()); };
    SkyConfig        cfg;
    cfg.task     = j.value("task", cfg.task);
    cfg.timeZone = j.value("time_zone", cfg.timeZone);
    cfg.ut1      = j.value("ut1", cfg.ut1);
    cfg.dut1S    = j.value("dut1_s", cfg.dut1S);
    geodesyjson::requireOneOf("sky.task", cfg.task, {"time", "sun", "daylight"});
    geodesyjson::requireOneOf("sky.ut1", cfg.ut1, {"table", "value"});
    if (!(std::abs(cfg.dut1S) <= MAX_DUT1)) {
        throw ConfigException(KEY + "dut1_s must be between -0.9 and 0.9 s.");
    }
    static_cast<void>(geodesy::TimeZone(cfg.timeZone));     // throws for an unknown zone
    cfg.site       = parseSite(section("site"));
    cfg.atmosphere = parseAtmosphere(section("atmosphere"));

    if (cfg.task == "time") {
        const nlohmann::json s = section("time");
        SkyTimeConfig&       c = cfg.time;
        c.file      = s.value("file", c.file);
        c.delimiter = s.value("delimiter", c.delimiter);
        c.format    = s.value("format", c.format);
        c.scale     = s.value("scale", c.scale);
        if (c.file.empty()) throw ConfigException(KEY + "time.file must not be empty.");
        requireDelimiter("time", c.delimiter);
        geodesyjson::requireOneOf("sky.time.format", c.format, {"calendar", "jd", "mjd", "gps_week"});
        geodesyjson::requireOneOf("sky.time.scale", c.scale, {"local", "utc", "ut1", "tai", "tt", "gps"});
        if (c.scale == "local" && c.format != "calendar") {
            throw ConfigException(KEY + "time.scale \"local\" needs the format \"calendar\".");
        }
    } else if (cfg.task == "sun") {
        const nlohmann::json s = section("sun");
        SkySunConfig&        c = cfg.sun;
        c.file        = s.value("file", c.file);
        c.delimiter   = s.value("delimiter", c.delimiter);
        c.start       = s.value("start", c.start);
        c.end         = s.value("end", c.end);
        c.stepMinutes = s.value("step_minutes", c.stepMinutes);
        requireDelimiter("sun", c.delimiter);
        if (c.file.empty() && (c.start.empty() || c.end.empty())) {
            throw ConfigException(KEY + "sun needs a file, or start and end.");
        }
        if (!(c.stepMinutes > 0.0)) throw ConfigException(KEY + "sun.step_minutes must be positive.");
    } else {
        const nlohmann::json s = section("daylight");
        SkyDaylightConfig&   c = cfg.daylight;
        c.start      = s.value("start", c.start);
        c.end        = s.value("end", c.end);
        c.horizonDeg = s.value("horizon_deg", c.horizonDeg);
        if (c.start.empty() || c.end.empty()) {
            throw ConfigException(KEY + "daylight.start and daylight.end must not be empty.");
        }
        requireRange("daylight.horizon_deg", c.horizonDeg, -3.0, 45.0);
    }
    return cfg;
}

} // namespace loki
