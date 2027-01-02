#include <loki/gnss/ionoConfigLoader.hpp>

#include <loki/core/configLoader.hpp>
#include <loki/core/configUtils.hpp>
#include <loki/core/exceptions.hpp>
#include <loki/gnss/gnssConfigLoader.hpp>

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
    return cfg;
}

} // namespace loki
