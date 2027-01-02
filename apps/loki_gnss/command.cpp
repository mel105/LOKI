#include <commands.hpp>

#include <loki/gnss/gnssTypes.hpp>
#include <loki/gnss/gnssAnalyzer.hpp>
#include <loki/gnss/gnssProductCatalog.hpp>
#include <loki/gnss/gnssConfig.hpp>
#include <loki/gnss/gnssSession.hpp>
#include <loki/gnss/gnssConfigLoader.hpp>
#include <loki/core/exceptions.hpp>
#include <loki/core/logger.hpp>
#include <loki/core/version.hpp>

#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

namespace fs = std::filesystem;

// =============================================================================
//  CLI
// =============================================================================

static void printHelp()
{
    std::cout
        << "loki_gnss " << loki::VERSION_STRING
        << " -- GNSS parsing and positioning pipeline\n"
        << "\nUsage:\n"
        << "  loki_gnss.exe <config.json> [options]\n"
        << "\nOptions:\n"
        << "  --help              Show this message and exit.\n"
        << "  --version           Show version string and exit.\n"
        << "  --download          Download missing input products, then run the task.\n"
        << "  --download-only     Download missing input products and exit.\n"
        << "  --dry-run           With --download: only list what would be downloaded.\n"
        << "  --station CODE      Override gnss.station (e.g. GOPE or GOPE00CZE).\n"
        << "  --date YYYY-MM-DD   Override gnss.year / gnss.doy.\n"
        << "\nInput files (nav_file, obs_file, ppp.sp3_file, ...) left empty in the\n"
        << "config are looked up in gnss.download.data_dir by station and date.\n"
        << "\nTasks (gnss.task in config):\n"
        << "  parse  -- Parse NAV + OBS, summary and sat-count plot.\n"
        << "  spp    -- Single Point Positioning (broadcast ephemeris).\n"
        << "  ppp    -- Precise Point Positioning (SP3 + CLK).\n"
        << "  kinematic_ppp -- PPP with a moving antenna (vehicle, train).\n"
        << "\nWith gnss.obs_file set, the day is taken from the observations and\n"
        << "--download fetches only NAV, SP3, CLK, OSB and ANTEX. obs_file may be a\n"
        << "list or contain * and ?; consecutive files are processed as one session.\n";
}

namespace {

struct CliArgs {
    bool                       showHelp   {false};
    bool                       showVersion{false};
    bool                       badArgs    {false};
    loki::gnss::SessionOptions session;
    std::filesystem::path      configPath {"config/gnss.json"};
};

} // namespace

static CliArgs parseArgs(int argc, char* argv[])
{
    CliArgs args;
    std::vector<const char*> rest(argv, argv + argc);
    args.session = loki::gnss::takeSessionOptions(rest);
    args.badArgs = args.session.bad;
    for (std::size_t i = 1; i < rest.size(); ++i) {
        const std::string_view arg(rest[i]);
        if      (arg == "--help"    || arg == "-h") { args.showHelp    = true; }
        else if (arg == "--version" || arg == "-v") { args.showVersion = true; }
        else if (!arg.empty() && arg[0] != '-') { args.configPath = rest[i]; }
        else {
            std::cerr << "[loki_gnss] Unknown option: " << arg << "\n";
            args.badArgs = true;
        }
    }
    return args;
}

/// Checks that every input the task needs is set and present; logs what is missing.
static bool checkInputs(const loki::GnssAppConfig& cfg)
{
    const auto& g = cfg.gnss;
    bool ok = true;
    auto need = [&](const std::string& path, const char* key) {
        std::error_code ec;
        if (path.empty()) {
            LOKI_ERROR(std::string("Missing input: gnss.") + key
                       + " is empty and no matching file was found in "
                       + g.download.dataDir + ". Run with --download.");
            ok = false;
        } else if (!std::filesystem::is_regular_file(path, ec)) {
            LOKI_ERROR(std::string("Missing input: gnss.") + key + " = " + path
                       + " does not exist. Run with --download.");
            ok = false;
        }
    };
    need(g.navFile, "nav_file");
    need(g.obsFile, "obs_file");
    for (const auto& d : g.extraDays) {
        const std::string day = " for " + std::to_string(d.year) + "/" + std::to_string(d.doy);
        need(d.navFile, ("nav_file" + day).c_str());
        if (!g.ppp.enabled) continue;
        need(d.sp3File, ("ppp.sp3_file" + day).c_str());
        need(d.clkFile, ("ppp.clk_file" + day).c_str());
    }
    if (g.ppp.enabled) {
        need(g.ppp.sp3File, "ppp.sp3_file");
        need(g.ppp.clkFile, "ppp.clk_file");
        if (g.ppp.osbFile.empty())
            LOKI_WARNING("PPP: no OSB file -- C1C code biases are not corrected.");
        if (g.ppp.antexFile.empty())
            LOKI_WARNING("PPP: no ANTEX file -- antenna phase centre offsets are not applied.");
    }
    return ok;
}

// =============================================================================
//  main
// =============================================================================

int loki::cmd::gnss(int argc, char* argv[])
{
    const CliArgs args = parseArgs(argc, argv);
    if (args.badArgs)     { printHelp(); return EXIT_FAILURE; }
    if (args.showHelp)    { printHelp(); return EXIT_SUCCESS; }
    if (args.showVersion) {
        std::cout << "loki_gnss " << loki::VERSION_STRING << "\n";
        return EXIT_SUCCESS;
    }

    // -- Config ----------------------------------------------------------------
    loki::GnssAppConfig cfg;
    try {
        cfg = loki::GnssConfigLoader::load(args.configPath);
        loki::gnss::applySessionOptions(args.session, cfg.gnss);
    } catch (const loki::LOKIException& ex) {
        std::cerr << "[LOKI ERROR] " << ex.what() << "\n";
        return EXIT_FAILURE;
    }

    try {
        loki::Logger::initDefault(cfg.logDir, "loki_gnss", cfg.output.logLevel);
    } catch (const loki::LOKIException& ex) {
        std::cerr << "[LOKI ERROR] Cannot init logger: " << ex.what() << "\n";
        return EXIT_FAILURE;
    }

    LOKI_INFO("loki_gnss " + std::string(loki::VERSION_STRING) + " started.");
    LOKI_INFO("Config:  " + args.configPath.string());
    LOKI_INFO("Station: " + cfg.gnss.station);
    LOKI_INFO("Task:    " + cfg.gnss.task);

    // -- Own OBS files: the day(s) come from the observations ------------------
    std::optional<loki::gnss::ObsFile> obs;
    std::vector<loki::gnss::ProductDate> extraDays;
    if (!cfg.gnss.obsFile.empty()) {
        try {
            obs = loki::gnss::loadObservations(cfg.gnss, cfg.workspace);
            extraDays = loki::gnss::takeDates(cfg.gnss, *obs);
        } catch (const loki::LOKIException& ex) {
            LOKI_ERROR(std::string("OBS parsing failed: ") + ex.what());
            return EXIT_FAILURE;
        }
    }

    // -- Download (optional) ---------------------------------------------------
    if (args.session.download) {
        try {
            const bool complete =
                loki::gnss::downloadInputs(cfg.gnss, extraDays, args.session.dryRun);
            if (args.session.dryRun || args.session.downloadOnly)
                return complete ? EXIT_SUCCESS : EXIT_FAILURE;
        } catch (const loki::LOKIException& ex) {
            LOKI_ERROR(std::string("Download failed: ") + ex.what());
            return EXIT_FAILURE;
        }
    }

    // -- Resolve empty input paths from the data directory ---------------------
    try {
        for (const auto& line : loki::gnss::resolveProductPaths(cfg.gnss, extraDays))
            LOKI_INFO("Input:   " + line);
    } catch (const loki::LOKIException& ex) {
        // Not fatal by itself: checkInputs() reports the inputs that are missing.
        LOKI_WARNING(std::string("Input lookup in data directory skipped: ") + ex.what());
    }
    if (loki::gnss::needsIonexMaps(cfg.gnss)) {
        cfg.gnss.corrections.ionexFiles = loki::gnss::findIonexFiles(cfg.gnss, extraDays);
        for (const auto& file : cfg.gnss.corrections.ionexFiles) LOKI_INFO("Input:   corrections.ionex_files = " + file);
    }
    if (!checkInputs(cfg)) return EXIT_FAILURE;

    // Log which pipeline stages are active.
    if (cfg.gnss.spp.enabled) LOKI_INFO("Stage:   SPP enabled (broadcast ephemeris).");
    if (cfg.gnss.ppp.enabled) LOKI_INFO("Stage:   PPP enabled (SP3 + CLK).");

    fs::create_directories(cfg.logDir);
    fs::create_directories(cfg.csvDir);
    fs::create_directories(cfg.imgDir);
    fs::create_directories(cfg.protocolsDir);

    // -- Parse NAV (always required) ------------------------------------------
    loki::gnss::NavFile nav;
    try {
        nav = loki::gnss::loadNavigation(cfg.gnss);
    } catch (const loki::LOKIException& ex) {
        LOKI_ERROR(std::string("NAV parsing failed: ") + ex.what());
        return EXIT_FAILURE;
    }

    // -- Parse OBS found in the data directory ---------------------------------
    if (!obs) {
        try {
            obs = loki::gnss::loadObservations(cfg.gnss, cfg.workspace);
        } catch (const loki::LOKIException& ex) {
            LOKI_ERROR(std::string("OBS parsing failed: ") + ex.what());
            return EXIT_FAILURE;
        }
    }

    // -- Run pipeline ----------------------------------------------------------
    try {
        loki::gnss::GnssAnalyzer analyzer(cfg);
        analyzer.run(nav, *obs);
    } catch (const loki::LOKIException& ex) {
        LOKI_ERROR(std::string("Pipeline failed: ") + ex.what());
        return EXIT_FAILURE;
    } catch (const std::exception& ex) {
        LOKI_ERROR(std::string("Unexpected error: ") + ex.what());
        return EXIT_FAILURE;
    }

    LOKI_INFO("loki_gnss finished successfully.");
    return EXIT_SUCCESS;
}