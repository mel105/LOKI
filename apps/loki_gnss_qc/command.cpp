#include <commands.hpp>

#include <loki/app/appRunner.hpp>
#include <loki/gnss/gnssProductCatalog.hpp>
#include <loki/gnss/gnssQcAnalyzer.hpp>
#include <loki/gnss/gnssQcConfigLoader.hpp>
#include <loki/gnss/gnssSession.hpp>

#include <cstdlib>
#include <optional>
#include <string>
#include <system_error>
#include <vector>

namespace {

const loki::app::AppSpec SPEC{
    .name          = "loki_gnss_qc",
    .description   = "Quality control of GNSS observations",
    .defaultConfig = "config/gnss_qc.json",
    .extraHelp     =
        "  --download          Download missing input files, then check them.\n"
        "  --download-only     Download missing input files and exit.\n"
        "  --dry-run           With --download: only list what would be downloaded.\n"
        "  --station CODE      Override gnss.station (e.g. GOPE or GOPE00CZE).\n"
        "  --date YYYY-MM-DD   Override gnss.year / gnss.doy.\n"
        "\nChecks RINEX 3 observations (gnss.obs_file): completeness, interruptions of the\n"
        "phase, jumps of the receiver clock, multipath and signal strength. The NAV file\n"
        "gives the elevations of satellites; without it missing satellites are not found.\n"
        "Files left empty are looked up in gnss.download.data_dir by station and date.\n"
        "The verdict (GOOD, WARNING, BAD) uses the limits in gnss_qc.limits. The program\n"
        "ends with success also for a bad file, only an error gives a failure.\n"
};

bool exists(const std::string& path)
{
    std::error_code ec;
    return !path.empty() && std::filesystem::is_regular_file(path, ec);
}

int check(loki::GnssQcAppConfig& cfg, const loki::gnss::SessionOptions& options)
{
    using namespace loki::gnss;
    loki::GnssConfig& g = cfg.gnss;
    applySessionOptions(options, g);

    // The day of own observations comes from the file.
    std::optional<ObsFile>   obs;
    std::vector<ProductDate> extraDays;
    if (!g.obsFile.empty()) {
        obs       = loadObservations(g, cfg.workspace);
        extraDays = takeDates(g, *obs);
    }
    if (options.download) {
        const bool complete = downloadInputs(g, extraDays, options.dryRun);
        if (options.dryRun || options.downloadOnly) return complete ? EXIT_SUCCESS : EXIT_FAILURE;
    }
    try {
        for (const auto& line : resolveProductPaths(g, extraDays)) LOKI_INFO("Input:   " + line);
    } catch (const loki::LOKIException& ex) {
        // Own files can have any station name; the checks below report what is missing.
        LOKI_WARNING(std::string("Input lookup in data directory skipped: ") + ex.what());
    }
    if (!obs) {
        if (!exists(g.obsFile))
            throw loki::FileNotFoundException("No observations: gnss.obs_file is empty and no file of "
                + g.station + " was found in " + g.download.dataDir + ". Run with --download.");
        obs = loadObservations(g, cfg.workspace);
    }

    bool navComplete = exists(g.navFile);
    for (const auto& d : g.extraDays) navComplete = navComplete && exists(d.navFile);
    std::optional<NavFile> nav;
    if (navComplete) {
        nav = loadNavigation(g);
    } else {
        LOKI_WARNING("No NAV file: elevations are unknown and missing satellites are not found. "
                     "Run with --download.");
        g.navFile.clear();
    }
    GnssQcAnalyzer(cfg).run(*obs, nav ? &*nav : nullptr);
    return EXIT_SUCCESS;
}

} // namespace

int loki::cmd::gnssQc(int argc, char* argv[])
{
    std::vector<const char*> args(argv, argv + argc);
    const auto               options = loki::gnss::takeSessionOptions(args);
    if (options.bad) return EXIT_FAILURE;
    return loki::app::run(static_cast<int>(args.size()), args.data(), SPEC, loki::GnssQcConfigLoader::load,
        [&options](loki::GnssQcAppConfig& cfg) { return check(cfg, options); });
}
