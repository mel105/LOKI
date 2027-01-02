#include <loki/gnss/tropoConfigLoader.hpp>

#include <loki/core/configLoader.hpp>
#include <loki/core/configUtils.hpp>
#include <loki/core/exceptions.hpp>
#include <loki/gnss/gnssConfigLoader.hpp>

using namespace loki;

namespace loki {

TropoAppConfig TropoConfigLoader::load(const std::filesystem::path& jsonPath)
{
    TropoAppConfig       cfg;
    const nlohmann::json j = ConfigLoader::loadBase(jsonPath, cfg);
    nlohmann::json       g = j.value("gnss", nlohmann::json::object());
    // Low satellites separate the zenith delay from the height, so the mask differs from loki_gnss.
    constexpr double DEFAULT_MASK_DEG = 5.0;
    if (!g.contains("elevation_mask_deg")) g["elevation_mask_deg"] = DEFAULT_MASK_DEG;
    if (!g.contains("constellations")) g["constellations"] = {"GPS", "GALILEO"};
    nlohmann::json& corrections = g["corrections"];
    for (const char* key : {"solid_tides", "phase_windup", "pco_pcv"})
        if (!corrections.contains(key)) corrections[key] = true;
    cfg.gnss  = GnssConfigLoader::parse(g, cfg.workspace);
    cfg.tropo = parse(j.value("tropo", nlohmann::json::object()), cfg.workspace);
    // The antenna does not move; the same products are looked up and downloaded as for PPP.
    cfg.gnss.task        = "static_ppp";
    cfg.gnss.mode        = "static";
    cfg.gnss.spp.enabled = false;
    cfg.gnss.ppp.enabled = true;
    if (cfg.tropo.task == "combine")
        cfg.gnss.download.products = {"tro"};
    else if (cfg.gnss.download.products.empty())
        cfg.gnss.download.products = {"obs", "sp3", "clk", "osb", "antex", "tro"};
    return cfg;
}

TropoConfig TropoConfigLoader::parse(const nlohmann::json& j, const std::filesystem::path& workspace)
{
    TropoConfig cfg;
    cfg.task = j.value("task", cfg.task);
    if (cfg.task != "station" && cfg.task != "combine")
        throw ConfigException("ConfigLoader: tropo.task must be 'station' or 'combine', got '" + cfg.task + "'.");
    cfg.intervalMin     = j.value("interval_min", cfg.intervalMin);
    cfg.gradients       = j.value("gradients", cfg.gradients);
    cfg.zenithNoiseMm   = j.value("zenith_noise_mm", cfg.zenithNoiseMm);
    cfg.gradientNoiseMm = j.value("gradient_noise_mm", cfg.gradientNoiseMm);
    constexpr double DAY_MIN = 1440.0;
    if (cfg.intervalMin < 1.0 || cfg.intervalMin > DAY_MIN)
        throw ConfigException("ConfigLoader: tropo.interval_min must be in [1, 1440].");
    if (cfg.zenithNoiseMm <= 0.0 || cfg.gradientNoiseMm <= 0.0)
        throw ConfigException("ConfigLoader: tropo.zenith_noise_mm and gradient_noise_mm must be > 0.");

    const auto path = [&workspace](const std::string& text) {
        return text.empty() ? text : configutil::resolvePath(text, workspace).string();
    };
    const nlohmann::json meteo = j.value("meteo", nlohmann::json::object());
    cfg.meteo.file          = path(meteo.value("file", std::string{}));
    cfg.meteo.antennaAboveM = meteo.value("antenna_above_m", cfg.meteo.antennaAboveM);

    const nlohmann::json era5 = j.value("era5", nlohmann::json::object());
    cfg.era5.enabled = era5.value("enabled", cfg.era5.enabled);
    cfg.era5.file    = path(era5.value("file", std::string{}));
    if (era5.contains("geoid_m") && !era5["geoid_m"].is_null()) cfg.era5.geoidM = era5["geoid_m"].get<double>();

    const nlohmann::json combine = j.value("combine", nlohmann::json::object());
    TropoCombineConfig&  c       = cfg.combine;
    c.northDeg     = combine.value("north_deg", c.northDeg);
    c.westDeg      = combine.value("west_deg", c.westDeg);
    c.southDeg     = combine.value("south_deg", c.southDeg);
    c.eastDeg      = combine.value("east_deg", c.eastDeg);
    c.variant      = combine.value("variant", c.variant);
    c.mapStepDeg   = combine.value("map_step_deg", c.mapStepDeg);
    c.mapIntervalH = combine.value("map_interval_h", c.mapIntervalH);
    c.networkFile  = path(combine.value("network_file", std::string{}));
    c.era5File     = path(combine.value("era5_file", std::string{}));
    c.terrainFile  = path(combine.value("terrain_file", std::string{}));
    c.pointsFile   = path(combine.value("points_file", std::string{}));
    c.exclude      = combine.value("exclude", c.exclude);
    if (combine.contains("map_height_m") && !combine["map_height_m"].is_null())
        c.mapHeightM = combine["map_height_m"].get<double>();
    constexpr double SMALLEST_DEG = 1.0, LARGEST_DEG = 60.0, FINEST_DEG = 0.02;
    const double     height = c.northDeg - c.southDeg, width = c.eastDeg - c.westDeg;
    if (c.northDeg > 85.0 || c.southDeg < -85.0 || c.westDeg < -180.0 || c.eastDeg > 180.0 || height < SMALLEST_DEG
        || width < SMALLEST_DEG || height > LARGEST_DEG || width > LARGEST_DEG)
        throw ConfigException("ConfigLoader: the area in tropo.combine must have 1 to 60 degrees in both directions, "
                              "north over south (at most 85 and -85) and east after west (-180 to 180).");
    if (c.mapStepDeg < FINEST_DEG || c.mapStepDeg > SMALLEST_DEG || c.mapIntervalH <= 0.0)
        throw ConfigException("ConfigLoader: tropo.combine.map_step_deg must be in [0.02, 1] and map_interval_h > 0.");

    const nlohmann::json reference = j.value("reference_file", nlohmann::json(""));
    if (reference.is_array()) {
        for (const auto& f : reference) cfg.referenceFiles.push_back(path(f.get<std::string>()));
    } else if (!reference.get<std::string>().empty()) {
        cfg.referenceFiles.push_back(path(reference.get<std::string>()));
    }
    return cfg;
}

} // namespace loki
