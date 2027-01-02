#include "loki/gnss/gnssConfigLoader.hpp"

#include "loki/core/configLoader.hpp"
#include "loki/core/configUtils.hpp"
#include "loki/core/exceptions.hpp"
#include "loki/core/logger.hpp"

#include <nlohmann/json.hpp>

#include <filesystem>
#include <string>
#include <vector>

using namespace loki;

namespace loki {

using json = nlohmann::json;
using configutil::getOrDefault;

// -----------------------------------------------------------------------------
//  GnssConfigLoader::load
// -----------------------------------------------------------------------------

GnssAppConfig GnssConfigLoader::load(const std::filesystem::path& jsonPath)
{
    GnssAppConfig cfg;
    const json j = ConfigLoader::loadBase(jsonPath, cfg);

    cfg.gnss = parse(j.value("gnss", json::object()), cfg.workspace);

    return cfg;
}

namespace {

/// Matches a file name against a pattern with * (any text) and ? (one character).
bool matchesWildcard(const std::string& name, const std::string& pattern)
{
    std::size_t n = 0, p = 0;
    std::size_t star = std::string::npos, mark = 0;
    while (n < name.size()) {
        if (p < pattern.size() && pattern[p] == '*') {
            star = p++;
            mark = n;
        } else if (p < pattern.size() && (pattern[p] == '?' || pattern[p] == name[n])) {
            ++p;
            ++n;
        } else if (star != std::string::npos) {
            p = star + 1;
            n = ++mark;
        } else {
            return false;
        }
    }
    while (p < pattern.size() && pattern[p] == '*') ++p;
    return p == pattern.size();
}

/// Expands * and ? in the file name of a path; other paths are returned as is.
std::vector<std::filesystem::path> expandWildcard(const std::filesystem::path& path)
{
    const std::string pattern = path.filename().string();
    if (pattern.find_first_of("*?") == std::string::npos) return {path};
    std::vector<std::filesystem::path> out;
    std::error_code ec;
    for (const auto& e : std::filesystem::directory_iterator(path.parent_path(), ec))
        if (e.is_regular_file() && matchesWildcard(e.path().filename().string(), pattern))
            out.push_back(e.path());
    if (out.empty())
        throw ConfigException("ConfigLoader: gnss.obs_file: no file matches '"
                              + path.string() + "'.");
    std::sort(out.begin(), out.end());
    return out;
}

} // namespace

GnssConfig GnssConfigLoader::parse(const nlohmann::json& j,
                                     const std::filesystem::path& workspaceDir)
{
    GnssConfig cfg;

    // -- task / mode -----------------------------------------------------------
    cfg.task = j.value("task", "parse");
    const std::vector<std::string> validTasks{
        "parse","spp","ppp","ppp_ar","rtk","kinematic_spp","kinematic_ppp"};
    if (std::find(validTasks.begin(), validTasks.end(), cfg.task) == validTasks.end())
        throw ConfigException(
            "ConfigLoader: gnss.task invalid: '" + cfg.task + "'.");

    cfg.mode = j.value("mode", "static");
    if (cfg.mode != "static" && cfg.mode != "kinematic")
        throw ConfigException(
            "ConfigLoader: gnss.mode must be 'static' or 'kinematic'.");

    // -- station / date --------------------------------------------------------
    cfg.station = j.value("station", "UNKN");
    if (cfg.station.size() > 9) cfg.station = cfg.station.substr(0, 9);
    cfg.year = j.value("year", 0);
    cfg.doy  = j.value("doy",  0);

    // -- crx2rnx ---------------------------------------------------------------
    {
        const std::string raw = j.value("crx2rnx_path", "tools/hatanaka/CRX2RNX");
        cfg.crx2rnxPath = configutil::resolvePath(raw, std::filesystem::current_path()).string();
    }

    // -- nav / obs files -------------------------------------------------------
    auto toFwd = [](std::filesystem::path p) {
        std::string s = p.string();
        for (char& c : s) { if (c == '\\') c = '/'; }
        return s;
    };
    if (j.contains("nav_file") && !j["nav_file"].get<std::string>().empty())
        cfg.navFile = toFwd(configutil::resolvePath(j["nav_file"].get<std::string>(), workspaceDir));
    // obs_file: one path, a path with * or ? in the file name, or a list of both.
    if (j.contains("obs_file")) {
        const auto raw = j["obs_file"].is_array()
            ? j["obs_file"].get<std::vector<std::string>>()
            : std::vector<std::string>{j["obs_file"].get<std::string>()};
        for (const auto& r : raw) {
            if (r.empty()) continue;
            for (const auto& p : expandWildcard(configutil::resolvePath(r, workspaceDir)))
                cfg.obsFiles.push_back(toFwd(p));
        }
        if (!cfg.obsFiles.empty()) cfg.obsFile = cfg.obsFiles.front();
    }

    // -- constellations / elevation mask ---------------------------------------
    if (j.contains("constellations") && j["constellations"].is_array())
        cfg.constellations = j["constellations"].get<std::vector<std::string>>();
    cfg.elevationMaskDeg = j.value("elevation_mask_deg", 10.0);
    if (cfg.elevationMaskDeg < 0.0 || cfg.elevationMaskDeg > 90.0)
        throw ConfigException("ConfigLoader: gnss.elevation_mask_deg must be in [0,90].");

    // -- spp -------------------------------------------------------------------
    if (j.contains("spp")) {
        const auto& s = j["spp"];
        cfg.spp.enabled               = s.value("enabled",                 false);
        cfg.spp.maxIterations         = s.value("max_iterations",          20);
        cfg.spp.convergenceThresholdM = s.value("convergence_threshold_m", 0.01);
        cfg.spp.weighting             = s.value("weighting",               "elevation");
        if (cfg.spp.weighting != "elevation" && cfg.spp.weighting != "uniform")
            throw ConfigException(
                "ConfigLoader: gnss.spp.weighting must be 'elevation' or 'uniform'.");
    }

    // -- ppp -------------------------------------------------------------------
     if (j.contains("ppp")) {
        const auto& p = j["ppp"];
        cfg.ppp.enabled               = p.value("enabled",                 false);
        cfg.ppp.ifCombination         = p.value("if_combination",          true);
        cfg.ppp.ambiguityResolution   = p.value("ambiguity_resolution",    false);
        cfg.ppp.maxIterations         = p.value("max_iterations",          20);
        cfg.ppp.convergenceThresholdM = p.value("convergence_threshold_m", 0.001);

        auto pppPath = [&](const std::string& key) -> std::string {
            if (!p.contains(key) || p[key].get<std::string>().empty()) return {};
            return configutil::resolvePath(p[key].get<std::string>(), workspaceDir).string();
        };

        cfg.ppp.sp3File         = pppPath("sp3_file");
        cfg.ppp.clkFile         = pppPath("clk_file");
        cfg.ppp.antexFile       = pppPath("antex_file");
        cfg.ppp.vmf3File        = pppPath("vmf3_file");
        cfg.ppp.oceanLoadingBlq = pppPath("ocean_loading_blq");
        cfg.ppp.osbFile         = pppPath("osb_file");   // unified -- removed osb_file duplicate
        // Empty sp3_file / clk_file are allowed: loki_gnss looks the products
        // up in gnss.download.data_dir and reports a clear error if absent.
    }

    // -- download --------------------------------------------------------------
    {
        const nlohmann::json d = j.value("download", nlohmann::json::object());
        const std::string dataDir = d.value("data_dir", std::string("INPUT/GNSS/gnss_data"));
        cfg.download.dataDir   = toFwd(configutil::resolvePath(dataDir, workspaceDir));
        cfg.download.stationId = d.value("station_id", std::string{});
        if (!cfg.download.stationId.empty() && cfg.download.stationId.size() != 9)
            throw ConfigException(
                "ConfigLoader: gnss.download.station_id must have 9 characters "
                "(e.g. 'GOPE00CZE'), got '" + cfg.download.stationId + "'.");
        if (d.contains("products") && d["products"].is_array())
            cfg.download.products = d["products"].get<std::vector<std::string>>();
        if (d.contains("orbit_products") && d["orbit_products"].is_array())
            cfg.download.orbitProducts = d["orbit_products"].get<std::vector<std::string>>();
        cfg.download.overwrite     = d.value("overwrite",        false);
        cfg.download.stallTimeoutS = d.value("stall_timeout_s",  60);
        if (cfg.download.stallTimeoutS <= 0)
            throw ConfigException("ConfigLoader: gnss.download.stall_timeout_s must be > 0.");
    }

    // -- rtk -------------------------------------------------------------------
    if (j.contains("rtk")) {
        const auto& r = j["rtk"];
        cfg.rtk.enabled               = r.value("enabled",                 false);
        cfg.rtk.maxIterations         = r.value("max_iterations",          20);
        cfg.rtk.convergenceThresholdM = r.value("convergence_threshold_m", 0.001);
        cfg.rtk.baseSource            = r.value("base_source",             "");
        cfg.rtk.baseX                 = r.value("base_x",                  0.0);
        cfg.rtk.baseY                 = r.value("base_y",                  0.0);
        cfg.rtk.baseZ                 = r.value("base_z",                  0.0);
        if (r.contains("base_obs_file") && !r["base_obs_file"].get<std::string>().empty())
            cfg.rtk.baseObsFile = toFwd(configutil::resolvePath(
                r["base_obs_file"].get<std::string>(), workspaceDir));
    }

    // -- kinematic -------------------------------------------------------------
    if (j.contains("kinematic")) {
        const auto& k = j["kinematic"];
        cfg.kinematic.processNoisePosM2s = k.value("process_noise_pos_m2s", 0.0);
        cfg.kinematic.processNoiseVelM2s3 = k.value("process_noise_vel_m2s3", 1.0);
        cfg.kinematic.filterDirection    = k.value("filter_direction",      "combined");
        cfg.kinematic.convergedSigmaM    = k.value("converged_sigma_m",     0.10);
        cfg.kinematic.maxGapS            = k.value("max_gap_s",             5.0);
        cfg.kinematic.antennaHeightM     = k.value("antenna_height_m",      0.0);
        cfg.kinematic.processNoiseClkM2s = k.value("process_noise_clk_m2s", 1.0e4);
        cfg.kinematic.outputTrajectory   = k.value("output_trajectory",     true);
        cfg.kinematic.mapVisualization   = k.value("map_visualization",     false);
        if (cfg.kinematic.filterDirection != "combined" && cfg.kinematic.filterDirection != "forward")
            throw ConfigException(
                "ConfigLoader: gnss.kinematic.filter_direction must be 'combined' or 'forward'.");
        if (cfg.kinematic.processNoisePosM2s < 0.0 || cfg.kinematic.processNoiseVelM2s3 <= 0.0
            || cfg.kinematic.processNoiseClkM2s <= 0.0)
            throw ConfigException(
                "ConfigLoader: gnss.kinematic process noise must be positive "
                "(process_noise_pos_m2s may be 0).");
        if (cfg.kinematic.convergedSigmaM <= 0.0 || cfg.kinematic.maxGapS <= 0.0)
            throw ConfigException(
                "ConfigLoader: gnss.kinematic.converged_sigma_m and max_gap_s must be > 0.");
    }
    // task "kinematic_ppp" is a shortcut for mode "kinematic" with PPP enabled.
    if (cfg.task == "kinematic_ppp") {
        cfg.mode        = "kinematic";
        cfg.ppp.enabled = true;
    }

    // -- corrections -----------------------------------------------------------
    if (j.contains("corrections")) {
        const auto& c = j["corrections"];
        cfg.corrections.ionosphere   = c.value("ionosphere",    "klobuchar");
        if (c.contains("ionex_files")) {
            for (const auto& file : c["ionex_files"].get<std::vector<std::string>>())
                if (!file.empty())
                    cfg.corrections.ionexFiles.push_back(toFwd(configutil::resolvePath(file, workspaceDir)));
        }
        cfg.corrections.troposphere  = c.value("troposphere",   "saastamoinen");
        cfg.corrections.sagnac       = c.value("sagnac",        true);
        cfg.corrections.solidTides   = c.value("solid_tides",   false);
        cfg.corrections.oceanLoading = c.value("ocean_loading", false);
        cfg.corrections.phaseWindup  = c.value("phase_windup",  false);
        cfg.corrections.pcoPcv       = c.value("pco_pcv",       false);
        // Note: "relativistic" key silently ignored if present -- dtr is
        // always active in KeplerOrbit::_keplerPropagate().

        const std::vector<std::string> validIono{"klobuchar","ionex","none"};
        if (std::find(validIono.begin(), validIono.end(),
                      cfg.corrections.ionosphere) == validIono.end())
            throw ConfigException(
                "ConfigLoader: gnss.corrections.ionosphere must be "
                "'klobuchar', 'ionex', or 'none'.");

        const std::vector<std::string> validTropo{"saastamoinen","vmf3","none"};
        if (std::find(validTropo.begin(), validTropo.end(),
                      cfg.corrections.troposphere) == validTropo.end())
            throw ConfigException(
                "ConfigLoader: gnss.corrections.troposphere must be "
                "'saastamoinen', 'vmf3', or 'none'.");
    }

    // -- quality ---------------------------------------------------------------
    if (j.contains("quality")) {
        const auto& q = j["quality"];
        cfg.quality.raim      = q.value("raim",      false);
        cfg.quality.residuals = q.value("residuals", false);
        cfg.quality.dop       = q.value("dop",       false);
    }

    // -- figures ---------------------------------------------------------------
    if (j.contains("figures")) {
        const auto& f = j["figures"];
        cfg.figures.satcount              = f.value("satcount",              true);
        cfg.figures.elevation             = f.value("elevation",             true);
        cfg.figures.skyplotConstellation  = f.value("skyplot_constellation", true);
        cfg.figures.skyplotPrn            = f.value("skyplot_prn",           true);
        cfg.figures.dop                   = f.value("dop",                   true);

        if (f.contains("spp")) {
            const auto& fs = f["spp"];
            cfg.figures.spp.clockbias       = fs.value("clockbias",        true);
            cfg.figures.spp.residuals       = fs.value("residuals",        true);
            cfg.figures.spp.isb             = fs.value("isb",              true);
            cfg.figures.spp.positionEcef    = fs.value("position_ecef",    false);
            cfg.figures.spp.positionError   = fs.value("position_error",   true);
            cfg.figures.spp.positionScatter = fs.value("position_scatter", true);
        }
        if (f.contains("ppp")) {
            const auto& fp = f["ppp"];
            cfg.figures.ppp.positionError = fp.value("position_error", true);
            cfg.figures.ppp.troposphere   = fp.value("troposphere",    true);
            cfg.figures.ppp.ambiguity     = fp.value("ambiguity",      true);
            cfg.figures.ppp.clockBias     = fp.value("clock_bias",     true);
            cfg.figures.ppp.diagnostics   = fp.value("diagnostics",    true);
        }
        if (f.contains("rtk")) {
            const auto& fr = f["rtk"];
            cfg.figures.rtk.positionError  = fr.value("position_error",  true);
            cfg.figures.rtk.baselineLength = fr.value("baseline_length", true);
        }
    }

    // -- reference_position ----------------------------------------------------
    if (j.contains("reference_position")) {
        const auto& r = j["reference_position"];
        cfg.referencePosition.enabled = r.value("enabled", false);
        cfg.referencePosition.x       = r.value("x",       0.0);
        cfg.referencePosition.y       = r.value("y",       0.0);
        cfg.referencePosition.z       = r.value("z",       0.0);
        cfg.referencePosition.source  = r.value("source",  "");
    }

    return cfg;
}

} // namespace loki
