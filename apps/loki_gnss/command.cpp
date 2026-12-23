#include <commands.hpp>

#include <loki/gnss/gnssTypes.hpp>
#include <loki/gnss/rinexNavParser.hpp>
#include <loki/gnss/rinexObsParser.hpp>
#include <loki/gnss/gnssAnalyzer.hpp>
#include <loki/gnss/gnssDownloader.hpp>
#include <loki/gnss/gnssProductCatalog.hpp>
#include <loki/gnss/sessionMerge.hpp>
#include <loki/gnss/gnssConfig.hpp>
#include <loki/gnss/gnssConfigLoader.hpp>
#include <loki/core/exceptions.hpp>
#include <loki/core/logger.hpp>
#include <loki/core/version.hpp>

#include <algorithm>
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
    bool                  showHelp    {false};
    bool                  showVersion {false};
    bool                  download    {false};
    bool                  downloadOnly{false};
    bool                  dryRun      {false};
    bool                  badArgs     {false};
    std::optional<std::string> station;
    std::optional<std::string> date;
    std::filesystem::path configPath  {"config/gnss.json"};
};

} // namespace

static CliArgs parseArgs(int argc, char* argv[])
{
    CliArgs args;
    for (int i = 1; i < argc; ++i) {
        const std::string_view arg(argv[i]);
        auto value = [&](std::optional<std::string>& dst) {
            if (i + 1 >= argc) {
                std::cerr << "[loki_gnss] Option " << arg << " needs a value.\n";
                args.badArgs = true;
                return;
            }
            dst = argv[++i];
        };
        if      (arg == "--help"    || arg == "-h") { args.showHelp    = true; }
        else if (arg == "--version" || arg == "-v") { args.showVersion = true; }
        else if (arg == "--download")      { args.download = true; }
        else if (arg == "--download-only") { args.download = true; args.downloadOnly = true; }
        else if (arg == "--dry-run")       { args.dryRun = true; }
        else if (arg == "--station")       { value(args.station); }
        else if (arg == "--date")          { value(args.date); }
        else if (!arg.empty() && arg[0] != '-') { args.configPath = argv[i]; }
        else {
            std::cerr << "[loki_gnss] Unknown option: " << arg << "\n";
            args.badArgs = true;
        }
    }
    if (args.dryRun && !args.download) {
        std::cerr << "[loki_gnss] --dry-run is only valid with --download.\n";
        args.badArgs = true;
    }
    return args;
}

/// Applies --station / --date. Product paths of the config belong to the
/// configured day, so they are cleared and looked up again.
static void applyOverrides(const CliArgs& args, loki::GnssConfig& g)
{
    if (!args.station && !args.date) return;
    if (args.station) {
        g.station = *args.station;
        if (g.station.size() == 9) g.download.stationId = g.station;
        else                       g.download.stationId.clear();
    }
    if (args.date) {
        const auto d = loki::gnss::ProductDate::fromIsoDate(*args.date);
        g.year = d.year;
        g.doy  = d.doy;
    }
    g.navFile.clear();
    g.obsFile.clear();
    g.obsFiles.clear();
    g.ppp.sp3File.clear();
    g.ppp.clkFile.clear();
    g.ppp.osbFile.clear();
}

/// Returns the CRX2RNX binary to use, or an empty string when none is found.
/// Tries the configured path, then <workspace>/tools/hatanaka/CRX2RNX, then
/// tools/hatanaka/CRX2RNX in $LOKI_ROOT (set by LOKI Studio, needed when the
/// programs run on another PC than they were built on) and in the LOKI source
/// tree this binary was built from.
static std::string findCrx2rnx(const std::string& configured,
                               const std::filesystem::path& workspace,
                               std::vector<std::string>& tried)
{
    std::vector<std::filesystem::path> bases{
        configured, workspace / "tools" / "hatanaka" / "CRX2RNX"};
    if (const char* root = std::getenv("LOKI_ROOT"); root != nullptr && *root != '\0')
        bases.push_back(std::filesystem::path(root) / "tools" / "hatanaka" / "CRX2RNX");
#ifdef LOKI_SOURCE_DIR
    bases.push_back(std::filesystem::path(LOKI_SOURCE_DIR) / "tools" / "hatanaka" / "CRX2RNX");
#endif
    std::error_code ec;
    for (const auto& b : bases) {
#ifdef _WIN32
        const std::filesystem::path exe = b.string() + ".exe";
        tried.push_back(exe.string());
        if (std::filesystem::is_regular_file(exe, ec)) return b.string();
#else
        tried.push_back(b.string());
        if (std::filesystem::is_regular_file(b, ec)) return b.string();
#endif
    }
    return {};
}

static bool endsWith(const std::string& s, std::string_view suffix)
{
    return s.size() >= suffix.size()
        && s.compare(s.size() - suffix.size(), suffix.size(), suffix) == 0;
}

/// Parses all OBS files of the session and joins them in time order.
/// Sets gnss.crx2rnx_path to the binary found when a file is compressed.
static loki::gnss::ObsFile loadObs(loki::GnssAppConfig& cfg)
{
    auto& g = cfg.gnss;
    const std::vector<std::string> files =
        g.obsFiles.empty() ? std::vector<std::string>{g.obsFile} : g.obsFiles;

    const bool hatanaka = std::any_of(files.begin(), files.end(), [](const std::string& f) {
        return endsWith(f, ".crx") || endsWith(f, ".crx.gz");
    });
    if (hatanaka) {
        std::vector<std::string> tried;
        const std::string crx = findCrx2rnx(g.crx2rnxPath, cfg.workspace, tried);
        if (crx.empty()) {
            std::string where;
            for (const auto& t : tried) where += "\n    " + t;
            throw loki::FileNotFoundException(
                "CRX2RNX (Hatanaka decompressor) not found. Tried:" + where
                + "\n  Download RNXCMP from https://terras.gsi.go.jp/ja/crx2rnx.html"
                  " and copy CRX2RNX (Windows: CRX2RNX.exe) to one of these paths,"
                  " or set gnss.crx2rnx_path.");
        }
        g.crx2rnxPath = crx;
    }

    loki::gnss::RinexObsParser::Config obsCfg;
    obsCfg.crx2rnxPath = g.crx2rnxPath;
    const loki::gnss::RinexObsParser parser(obsCfg);
    std::vector<loki::gnss::ObsFile> parts;
    for (const auto& f : files) {
        LOKI_INFO("Parsing OBS: " + f);
        parts.push_back(parser.parseGz(f));
        LOKI_INFO("OBS: " + std::to_string(parts.back().epochs.size()) + " epochs.");
    }
    if (parts.size() == 1) return std::move(parts.front());
    loki::gnss::ObsFile obs = loki::gnss::mergeObsFiles(std::move(parts));
    LOKI_INFO("OBS: " + std::to_string(obs.epochs.size()) + " epochs in "
              + std::to_string(files.size()) + " files.");
    return obs;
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
        applyOverrides(args, cfg.gnss);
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
            obs = loadObs(cfg);
            const auto days = loki::gnss::observedDays(*obs);
            if (days.empty()) throw loki::DataException("The OBS file contains no epochs.");
            if (cfg.gnss.year != days.front().year || cfg.gnss.doy != days.front().doy) {
                cfg.gnss.year = days.front().year;
                cfg.gnss.doy  = days.front().doy;
                LOKI_INFO("Date:    " + std::to_string(cfg.gnss.year) + "/"
                          + std::to_string(cfg.gnss.doy) + " taken from the OBS file.");
            }
            extraDays.assign(days.begin() + 1, days.end());
        } catch (const loki::LOKIException& ex) {
            LOKI_ERROR(std::string("OBS parsing failed: ") + ex.what());
            return EXIT_FAILURE;
        }
    }

    // -- Download (optional) ---------------------------------------------------
    if (args.download) {
        try {
            std::vector<loki::GnssConfig> days{cfg.gnss};
            for (const auto& d : extraDays) {
                loki::GnssConfig c = cfg.gnss;
                c.year = d.year;
                c.doy  = d.doy;
                // Biases and antennas are taken from the first day.
                if (c.download.products.empty())
                    c.download.products = c.ppp.enabled
                        ? std::vector<std::string>{"nav", "sp3", "clk"}
                        : std::vector<std::string>{"nav"};
                days.push_back(std::move(c));
            }
            std::size_t total = 0, failed = 0;
            for (const auto& c : days) {
                for (const auto& o : loki::gnss::GnssDownloader(c).run(args.dryRun)) {
                    ++total;
                    if (o.status == loki::gnss::DownloadOutcome::Status::FAILED) ++failed;
                }
            }
            LOKI_INFO("Download: " + std::to_string(total - failed)
                      + " of " + std::to_string(total) + " files available.");
            if (args.dryRun || args.downloadOnly)
                return failed == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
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
        loki::gnss::RinexNavParser navParser;
        LOKI_INFO("Parsing NAV: " + cfg.gnss.navFile);
        nav = navParser.parseGz(cfg.gnss.navFile);
        for (const auto& d : cfg.gnss.extraDays) {
            LOKI_INFO("Parsing NAV: " + d.navFile);
            loki::gnss::appendNav(nav, navParser.parseGz(d.navFile));
        }
        LOKI_INFO("NAV: GPS=" + std::to_string(nav.gpsEph.size())
                  + " GAL=" + std::to_string(nav.galEph.size())
                  + " GLO=" + std::to_string(nav.gloEph.size()));
    } catch (const loki::LOKIException& ex) {
        LOKI_ERROR(std::string("NAV parsing failed: ") + ex.what());
        return EXIT_FAILURE;
    }

    // -- Parse OBS found in the data directory ---------------------------------
    if (!obs) {
        try {
            obs = loadObs(cfg);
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