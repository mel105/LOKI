#include <commands.hpp>

#include <loki/app/appRunner.hpp>
#include <loki/gnss/gnssProductCatalog.hpp>
#include <loki/gnss/gnssSession.hpp>
#include <loki/gnss/ionexFile.hpp>
#include <loki/gnss/ionoAnalyzer.hpp>
#include <loki/gnss/ionoConfigLoader.hpp>
#include <loki/gnss/tecMapAnalyzer.hpp>

#include <cstdlib>
#include <optional>
#include <string>
#include <system_error>
#include <vector>

namespace {

constexpr std::size_t STATION_LETTERS = 4, STATION_ID_LETTERS = 9;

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
        "\niono.task = map: maps of TEC over an area from the stations in iono.map.stations. --download\n"
        "gets their OBS files one after another.\n"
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

/// Task "map": TEC of several stations and maps over an area.
int computeMap(loki::IonoAppConfig& cfg, const loki::gnss::SessionOptions& options)
{
    using namespace loki::gnss;
    loki::GnssConfig&          g = cfg.gnss;
    const loki::IonoMapConfig& c = cfg.iono.map;
    if (options.date) cfg.iono.ionexFiles.clear();
    if (options.station)
        throw loki::ConfigException("--station is for iono.task = station; stations of the map are in iono.map.stations.");
    applySessionOptions(options, g);
    if (c.stations.empty() && c.obsFiles.empty())
        throw loki::ConfigException("iono.map needs stations or obs_files.");

    // -- Inputs of every station --------------------------------------------------------
    std::vector<loki::GnssConfig> sessions;
    if (!c.obsFiles.empty()) {
        for (const auto& file : c.obsFiles) {
            loki::GnssConfig s = g;
            s.station          = std::filesystem::path(file).filename().string().substr(0, STATION_LETTERS);
            s.obsFile          = file;
            s.obsFiles         = {file};
            sessions.push_back(std::move(s));
        }
    } else {
        for (const auto& name : c.stations) {
            if (name.size() != STATION_LETTERS && name.size() != STATION_ID_LETTERS)
                throw loki::ConfigException("iono.map.stations: '" + name + "' must have 4 or 9 characters.");
            loki::GnssConfig s   = g;
            s.station            = name.substr(0, STATION_LETTERS);
            s.obsFile.clear();
            s.obsFiles.clear();
            s.download.stationId = name.size() == STATION_ID_LETTERS ? name : std::string{};
            s.download.products  = {"obs"};
            sessions.push_back(std::move(s));
        }
    }
    if (options.download) {
        loki::GnssConfig common  = g;
        common.station           = sessions.front().station;
        common.download.products = {"nav", "osb", "ion"};
        bool complete            = downloadInputs(common, {}, options.dryRun);
        // One after another: servers refuse more connections at once.
        if (c.obsFiles.empty())
            for (const auto& s : sessions) complete = downloadInputs(s, {}, options.dryRun) && complete;
        if (options.dryRun || options.downloadOnly) return complete ? EXIT_SUCCESS : EXIT_FAILURE;
    }
    g.station = sessions.front().station;
    g.obsFile.clear();
    g.obsFiles.clear();
    g.download.stationId = sessions.front().download.stationId;
    const auto find = [&g](std::string& path, GnssProduct product, const std::string& what) {
        if (path.empty()) path = makeCatalog(g).findLocal(product).generic_string();
        if (!exists(path))
            throw loki::FileNotFoundException(what + " not found" + (path.empty() ? "" : ": " + path)
                                              + ". Run with --download (folder " + g.download.dataDir + ").");
    };
    find(g.navFile, GnssProduct::NAV, "Navigation messages");
    find(g.ppp.osbFile, GnssProduct::OSB, "Biases of the signals");
    const NavFile nav  = loadNavigation(g);
    const OsbFile osb  = ObsBiasParser{}.parseGz(g.ppp.osbFile);
    const auto    maps = loadMaps(cfg, {});

    // -- TEC of every station ---------------------------------------------------------------
    std::vector<NamedStationTec> stations;
    std::vector<std::string>     failed;
    for (auto& s : sessions) {
        try {
            if (s.obsFile.empty()) {
                s.obsFile = makeCatalog(s).findLocal(GnssProduct::OBS).generic_string();
                if (s.obsFile.empty()) throw loki::FileNotFoundException("no observations, run with --download");
                s.obsFiles = {s.obsFile};
            }
            const ObsFile obs = loadObservations(s, cfg.workspace);
            if (!c.obsFiles.empty() && obs.receiver.markerName.size() >= STATION_LETTERS)
                s.station = obs.receiver.markerName.substr(0, STATION_LETTERS);
            stations.push_back({s.station, StationTec(cfg.iono, g.constellations, g.elevationMaskDeg)
                .compute(obs, nav, osb, knownReceiverBiases(cfg.iono, maps ? &*maps : nullptr, s.station))});
            LOKI_INFO("TEC of " + s.station + ": " + std::to_string(stations.back().tec.arcs.size()) + " parts of satellites");
        } catch (const loki::LOKIException& ex) {
            LOKI_WARNING("Station " + s.station + " left out: " + ex.what());
            failed.push_back(s.station + ": " + ex.what());
        }
    }
    TecMapAnalyzer(cfg).run(stations, failed, maps ? &*maps : nullptr);
    return EXIT_SUCCESS;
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
        [&options](loki::IonoAppConfig& cfg) { return cfg.iono.task == "map" ? computeMap(cfg, options) : compute(cfg, options); });
}
