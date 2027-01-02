#include <loki/gnss/ionoConfigLoader.hpp>

#include <loki/core/configLoader.hpp>
#include <loki/core/configUtils.hpp>
#include <loki/core/exceptions.hpp>
#include <loki/gnss/gnssConfigLoader.hpp>

#include <cmath>

using namespace loki;

namespace loki {

IonoAppConfig IonoConfigLoader::load(const std::filesystem::path& jsonPath)
{
    IonoAppConfig        cfg;
    const nlohmann::json j = ConfigLoader::loadBase(jsonPath, cfg);
    nlohmann::json       g = j.value("gnss", nlohmann::json::object());
    if (!g.contains("constellations")) g["constellations"] = {"GPS", "GALILEO"};
    cfg.gnss = GnssConfigLoader::parse(g, cfg.workspace);
    cfg.iono = parse(j.value("iono", nlohmann::json::object()), cfg.workspace);
    for (const auto& s : cfg.gnss.constellations)
        if (s != "GPS" && s != "GALILEO")
            throw ConfigException("ConfigLoader: loki_iono uses only GPS and GALILEO, not " + s
                                  + ": biases of the signals of other satellites are not published in a usable form.");
    // The biases of signals are looked up like for PPP.
    cfg.gnss.task        = "parse";
    cfg.gnss.spp.enabled = false;
    cfg.gnss.ppp.enabled = true;
    if (cfg.gnss.download.products.empty()) cfg.gnss.download.products = {"obs", "nav", "osb", "ion"};
    return cfg;
}

IonoConfig IonoConfigLoader::parse(const nlohmann::json& j, const std::filesystem::path& workspace)
{
    IonoConfig cfg;
    cfg.task          = j.value("task", cfg.task);
    if (cfg.task != "station" && cfg.task != "map")
        throw ConfigException("ConfigLoader: iono.task must be 'station' or 'map', got '" + cfg.task + "'.");
    cfg.shellHeightKm = j.value("shell_height_km", cfg.shellHeightKm);
    cfg.mapping       = j.value("mapping", cfg.mapping);
    cfg.receiverBias  = j.value("receiver_bias", cfg.receiverBias);
    cfg.sampleS       = j.value("sample_s", cfg.sampleS);
    cfg.nodeMin       = j.value("node_min", cfg.nodeMin);
    cfg.minArcMin     = j.value("min_arc_min", cfg.minArcMin);
    cfg.rotiLimit     = j.value("roti_limit", cfg.rotiLimit);
    if (cfg.shellHeightKm < 200.0 || cfg.shellHeightKm > 1000.0)
        throw ConfigException("ConfigLoader: iono.shell_height_km must be in [200, 1000].");
    if (cfg.mapping != "mslm" && cfg.mapping != "slm")
        throw ConfigException("ConfigLoader: iono.mapping must be 'mslm' or 'slm', got '" + cfg.mapping + "'.");
    if (cfg.receiverBias != "estimate" && cfg.receiverBias != "maps")
        throw ConfigException("ConfigLoader: iono.receiver_bias must be 'estimate' or 'maps', got '" + cfg.receiverBias
                              + "'.");
    if (cfg.sampleS < 30.0 || cfg.sampleS > 1800.0)
        throw ConfigException("ConfigLoader: iono.sample_s must be in [30, 1800].");
    if (cfg.nodeMin < 10.0 || cfg.nodeMin > 180.0)
        throw ConfigException("ConfigLoader: iono.node_min must be in [10, 180].");
    if (cfg.minArcMin <= 0.0 || cfg.rotiLimit <= 0.0)
        throw ConfigException("ConfigLoader: iono.min_arc_min and roti_limit must be > 0.");
    if (j.contains("ionex_files")) {
        const auto add = [&](const nlohmann::json& f) {
            if (const auto text = f.get<std::string>(); !text.empty())
                cfg.ionexFiles.push_back(configutil::resolvePath(text, workspace).string());
        };
        if (j["ionex_files"].is_array()) for (const auto& f : j["ionex_files"]) add(f);
        else add(j["ionex_files"]);
    }
    if (j.contains("map")) cfg.map = parseMap(j["map"], workspace);
    return cfg;
}

IonoMapConfig IonoConfigLoader::parseMap(const nlohmann::json& j, const std::filesystem::path& workspace)
{
    IonoMapConfig cfg;
    cfg.stations = j.value("stations", cfg.stations);
    for (const auto& file : j.value("obs_files", std::vector<std::string>{}))
        if (!file.empty()) cfg.obsFiles.push_back(configutil::resolvePath(file, workspace).string());
    cfg.southDeg      = j.value("south_deg", cfg.southDeg);
    cfg.northDeg      = j.value("north_deg", cfg.northDeg);
    cfg.westDeg       = j.value("west_deg", cfg.westDeg);
    cfg.eastDeg       = j.value("east_deg", cfg.eastDeg);
    cfg.latStepDeg    = j.value("lat_step_deg", cfg.latStepDeg);
    cfg.lonStepDeg    = j.value("lon_step_deg", cfg.lonStepDeg);
    cfg.stepMin       = j.value("step_min", cfg.stepMin);
    cfg.method        = j.value("method", cfg.method);
    cfg.idwPower      = j.value("idw_power", cfg.idwPower);
    cfg.idwPoints     = j.value("idw_points", cfg.idwPoints);
    cfg.filter        = j.value("filter", cfg.filter);
    cfg.maxDistanceKm = j.value("max_distance_km", cfg.maxDistanceKm);
    const auto fits = [](double size, double step) {
        constexpr double TOLERANCE = 1.0e-6, TENTH = 0.1;
        // IONEX writes coordinates with one decimal.
        return step >= TENTH - TOLERANCE && std::abs(step / TENTH - std::round(step / TENTH)) < TOLERANCE && size >= step
            && std::abs(size / step - std::round(size / step)) < TOLERANCE;
    };
    if (cfg.southDeg < -87.5 || cfg.northDeg > 87.5 || cfg.westDeg < -180.0 || cfg.eastDeg > 180.0
        || !fits(cfg.northDeg - cfg.southDeg, cfg.latStepDeg) || !fits(cfg.eastDeg - cfg.westDeg, cfg.lonStepDeg))
        throw ConfigException("ConfigLoader: the area of iono.map must be from the south to the north and from the west to the "
                              "east, its size a multiple of lat_step_deg and lon_step_deg, and the steps multiples of 0.1.");
    if (cfg.stepMin < 1.0 || cfg.stepMin > 360.0)
        throw ConfigException("ConfigLoader: iono.map.step_min must be in [1, 360].");
    if (cfg.method != "idw" && cfg.method != "tps" && cfg.method != "kriging")
        throw ConfigException("ConfigLoader: iono.map.method must be 'idw', 'tps' or 'kriging', got '" + cfg.method + "'.");
    if (cfg.filter != "robust" && cfg.filter != "quantile" && cfg.filter != "none")
        throw ConfigException("ConfigLoader: iono.map.filter must be 'robust', 'quantile' or 'none', got '" + cfg.filter + "'.");
    if (cfg.idwPower <= 0.0 || cfg.idwPoints < 1 || cfg.maxDistanceKm <= 0.0)
        throw ConfigException("ConfigLoader: iono.map.idw_power, idw_points and max_distance_km must be > 0.");
    return cfg;
}

} // namespace loki
