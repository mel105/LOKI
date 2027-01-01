#include "geodesyJson.hpp"

#include "loki/core/exceptions.hpp"

#include <algorithm>

using namespace loki;

namespace loki::geodesyjson {

void requireOneOf(const std::string& key, const std::string& value,
                  const std::vector<std::string>& valid)
{
    if (std::find(valid.begin(), valid.end(), value) != valid.end()) return;
    std::string list;
    for (const std::string& v : valid) list += (list.empty() ? "" : ", ") + v;
    throw ConfigException("ConfigLoader: " + key + " '" + value
                          + "' not recognised. Valid: " + list + ".");
}

void requireRange(const std::string& key, double value, double low, double high)
{
    if (!(value >= low && value <= high)) {
        throw ConfigException("ConfigLoader: " + key + " must be in [" + std::to_string(static_cast<int>(low)) + ", "
                              + std::to_string(static_cast<int>(high)) + "].");
    }
}

void requireSystem(const std::string& key, const std::string& value)
{
    requireOneOf(key, value, {"ecef", "geod", "geodetic", "sphere", "enu"});
}

void requireSystemOrProjection(const std::string& key, const std::string& value)
{
    requireOneOf(key, value, {"ecef", "geod", "geodetic", "sphere", "enu", "utm", "laea", "lcc",
                              "jtsk"});
}

void requireEllipsoid(const std::string& key, const std::string& value)
{
    requireOneOf(key, value, {"WGS84", "WGS-84", "GRS80", "GRS-80", "Bessel", "Krasovsky",
                              "Clarke1866", "Clarke-1866"});
}

GeodesyEnuOriginConfig parseEnuOrigin(const std::string& key, const nlohmann::json& j)
{
    GeodesyEnuOriginConfig o;
    o.lat = j.value("lat", 0.0);
    o.lon = j.value("lon", 0.0);
    o.h   = j.value("h", 0.0);
    if (o.lat < -90.0 || o.lat > 90.0) {
        throw ConfigException("ConfigLoader: " + key + ".lat must be in [-90, 90].");
    }
    if (o.lon < -180.0 || o.lon > 180.0) {
        throw ConfigException("ConfigLoader: " + key + ".lon must be in [-180, 180].");
    }
    return o;
}

} // namespace loki::geodesyjson
