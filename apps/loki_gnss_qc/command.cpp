#include <commands.hpp>

#include <loki/app/appRunner.hpp>
#include <loki/gnss/antexParser.hpp>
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
    .description   = "Quality control of GNSS files: RINEX, SP3, CLK",
    .defaultConfig = "config/gnss_qc.json",
    .extraHelp     =
        "  --download          Download missing input files, then check them.\n"
        "  --download-only     Download missing input files and exit.\n"
        "  --dry-run           With --download: only list what would be downloaded.\n"
        "  --station CODE      Override gnss.station (e.g. GOPE or GOPE00CZE).\n"
        "  --date YYYY-MM-DD   Override gnss.year / gnss.doy.\n"
        "\nChecks the files that are given or found:\n"
        "  OBS  gnss.obs_file      completeness, interruptions of the phase, clock jumps,\n"
        "                          multipath and strength of signals\n"
        "  SP3  gnss.ppp.sp3_file  gaps, wrong positions, distance from a computed orbit\n"
        "  CLK  gnss.ppp.clk_file  gaps and jumps, agreement with SP3\n"
        "  NAV  gnss.nav_file      broadcast orbits and clocks against SP3 and CLK; gives the\n"
        "                          elevations for OBS\n"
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
    const bool hasSp3 = !g.ppp.sp3File.empty(), hasClk = !g.ppp.clkFile.empty();
    if (!obs) {
        if (exists(g.obsFile)) {
            obs = loadObservations(g, cfg.workspace);
        } else if (hasSp3 || hasClk) {
            LOKI_WARNING("No observations of " + g.station + ", only the products are checked.");
            g.obsFile.clear();
        } else {
            throw loki::FileNotFoundException("Nothing to check: gnss.obs_file, gnss.ppp.sp3_file and gnss.ppp.clk_file "
                "are empty and no file of " + g.station + " was found in " + g.download.dataDir + ". Run with --download.");
        }
    }

    bool navComplete = exists(g.navFile);
    for (const auto& d : g.extraDays) navComplete = navComplete && exists(d.navFile);
    std::optional<NavFile> nav;
    if (navComplete) {
        nav = loadNavigation(g);
    } else {
        LOKI_WARNING("No NAV file: elevations are unknown, missing satellites are not found and the messages are "
                     "not compared with SP3. Run with --download.");
        g.navFile.clear();
    }
    std::optional<Sp3File>   sp3;
    std::optional<ClkFile>   clk;
    std::optional<AntexFile> antex;
    if (hasSp3) sp3 = loadOrbits(g);
    else LOKI_INFO("No SP3 file, precise orbits are not checked.");
    if (hasClk) clk = loadClocks(g);
    if (nav && sp3 && exists(g.ppp.antexFile)) {
        LOKI_INFO("Parsing ANTEX: " + g.ppp.antexFile);
        antex = AntexParser{}.parse(g.ppp.antexFile);
    }
    const auto given = [](const auto& file) { return file ? &*file : nullptr; };
    GnssQcAnalyzer(cfg).run({given(obs), given(nav), given(sp3), given(clk), given(antex)});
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
