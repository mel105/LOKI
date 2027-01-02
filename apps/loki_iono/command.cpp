#include <commands.hpp>

#include <loki/app/appRunner.hpp>
#include <loki/gnss/gnssProductCatalog.hpp>
#include <loki/gnss/gnssSession.hpp>
#include <loki/gnss/ionexFile.hpp>
#include <loki/gnss/ionoAnalyzer.hpp>
#include <loki/gnss/ionoConfigLoader.hpp>

#include <cstdlib>
#include <optional>
#include <string>
#include <system_error>
#include <vector>

namespace {

const loki::app::AppSpec SPEC{
    .name          = "loki_iono",
    .description   = "Ionosphere (TEC) over a GNSS station",
    .defaultConfig = "config/iono.json",
    .extraHelp     =
        "  --download          Download missing input files, then compute.\n"
        "  --download-only     Download missing input files and exit.\n"
        "  --dry-run           With --download: only list what would be downloaded.\n"
        "  --station CODE      Override gnss.station (e.g. GOPE or GOPE00CZE).\n"
        "  --date YYYY-MM-DD   Override gnss.year / gnss.doy.\n"
        "\nInput files (files left empty are looked up in gnss.download.data_dir):\n"
        "  OBS    gnss.obs_file       code and phase on two frequencies, GPS and Galileo\n"
        "  NAV    gnss.nav_file       directions to satellites\n"
        "  OSB    gnss.ppp.osb_file   biases of the signals of satellites\n"
        "  IONEX  iono.ionex_files    global maps to compare with, not needed\n"
};

bool exists(const std::string& path)
{
    std::error_code ec;
    return !path.empty() && std::filesystem::is_regular_file(path, ec);
}

/// Maps of all days of the session; a day without a file is skipped.
std::optional<loki::gnss::IonexFile> loadMaps(loki::IonoAppConfig& cfg,
                                              const std::vector<loki::gnss::ProductDate>& extraDays)
{
    using namespace loki::gnss;
    auto& files = cfg.iono.ionexFiles;
    if (files.empty()) {
        const auto take = [&files](const loki::GnssConfig& g) {
            const auto found = makeCatalog(g).findLocal(GnssProduct::ION);
            if (!found.empty()) files.push_back(found.generic_string());
        };
        loki::GnssConfig day = cfg.gnss;
        try {
            take(day);
            for (const auto& d : extraDays) {
                day.year = d.year;
                day.doy  = d.doy;
                take(day);
            }
        } catch (const loki::ConfigException& ex) {
            LOKI_WARNING(std::string("Lookup of maps skipped: ") + ex.what());
        }
    }
    std::optional<IonexFile> maps;
    for (const auto& file : files) {
        LOKI_INFO("Parsing IONEX: " + file);
        IonexFile next = readIonex(file);
        if (maps) appendIonex(*maps, next);
        else maps = std::move(next);
    }
    if (!maps) LOKI_WARNING("No global maps, TEC is not compared. Run with --download.");
    return maps;
}

int compute(loki::IonoAppConfig& cfg, const loki::gnss::SessionOptions& options)
{
    using namespace loki::gnss;
    loki::GnssConfig& g = cfg.gnss;
    if (options.station || options.date) cfg.iono.ionexFiles.clear();
    applySessionOptions(options, g);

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
        LOKI_WARNING(std::string("Input lookup in data directory skipped: ") + ex.what());
    }
    const auto need = [&g](const std::string& path, const std::string& what, const std::string& key) {
        if (!exists(path))
            throw loki::FileNotFoundException(what + " not found" + (path.empty() ? "" : ": " + path) + ". Set " + key
                                              + " or run with --download (folder " + g.download.dataDir + ").");
    };
    if (!obs) need(g.obsFile, "Observations of " + g.station, "gnss.obs_file");
    need(g.navFile, "Navigation messages", "gnss.nav_file");
    for (const auto& d : g.extraDays) need(d.navFile, "Navigation messages of the next day", "gnss.nav_file");
    need(g.ppp.osbFile, "Biases of the signals", "gnss.ppp.osb_file");
    if (!obs) obs = loadObservations(g, cfg.workspace);
    const NavFile nav = loadNavigation(g);
    LOKI_INFO("Parsing biases: " + g.ppp.osbFile);
    const OsbFile osb  = ObsBiasParser{}.parseGz(g.ppp.osbFile);
    const auto    maps = loadMaps(cfg, extraDays);
    IonoAnalyzer(cfg).run({&*obs, &nav, &osb, maps ? &*maps : nullptr});
    return EXIT_SUCCESS;
}

} // namespace

int loki::cmd::iono(int argc, char* argv[])
{
    std::vector<const char*> args(argv, argv + argc);
    const auto               options = loki::gnss::takeSessionOptions(args);
    if (options.bad) return EXIT_FAILURE;
    return loki::app::run(static_cast<int>(args.size()), args.data(), SPEC, loki::IonoConfigLoader::load,
        [&options](loki::IonoAppConfig& cfg) { return compute(cfg, options); });
}
