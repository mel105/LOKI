#include <commands.hpp>

#include <loki/app/appRunner.hpp>
#include <loki/core/exceptions.hpp>
#include <loki/gnss/gnssProductCatalog.hpp>
#include <loki/gnss/gnssSession.hpp>
#include <loki/gnss/tropoAnalyzer.hpp>
#include <loki/gnss/tropoConfigLoader.hpp>

#include <algorithm>
#include <cstdlib>
#include <string>
#include <system_error>
#include <vector>

namespace {

const loki::app::AppSpec SPEC{
    .name          = "loki_tropo",
    .description   = "Delay of signals in the troposphere and water vapour from GNSS",
    .defaultConfig = "config/tropo.json",
    .extraHelp     =
        "  --download          Download missing input files, then compute.\n"
        "  --download-only     Download missing input files and exit.\n"
        "  --dry-run           With --download: only list what would be downloaded.\n"
        "  --station CODE      Override gnss.station (e.g. GOPE or GOPE00CZE).\n"
        "  --date YYYY-MM-DD   Override gnss.year / gnss.doy.\n"
        "\nInput: observations of a fixed station, precise orbits and clocks of the day\n"
        "(gnss.obs_file, gnss.ppp.sp3_file, gnss.ppp.clk_file). Files left empty are looked\n"
        "up in gnss.download.data_dir by station and date.\n"
        "Output: the total zenith delay (ZTD) and gradients. With the actual pressure in\n"
        "tropo.meteo.file also the hydrostatic and wet delay and the water vapour (IWV).\n"
        "The result is compared with the official solutions of EUREF and CODE when their\n"
        "files are given (tropo.reference_file) or found.\n"
};

/// Official solutions of all days of the session that are in the data directory.
std::vector<std::string> findReferences(const loki::GnssConfig& g,
                                        const std::vector<loki::gnss::ProductDate>& extraDays)
{
    using namespace loki::gnss;
    std::vector<std::string> out;
    const auto               add = [&](const loki::GnssConfig& cfg) {
        const GnssProductCatalog catalog = makeCatalog(cfg);
        for (const char* source : {TRO_EUREF, TRO_CODE}) {
            const std::string path = catalog.findLocal(GnssProduct::TRO, source).generic_string();
            if (!path.empty() && std::find(out.begin(), out.end(), path) == out.end()) out.push_back(path);
        }
    };
    add(g);
    for (const auto& d : extraDays) {
        loki::GnssConfig c = g;
        c.year = d.year;
        c.doy  = d.doy;
        add(c);
    }
    return out;
}

int compute(loki::TropoAppConfig& cfg, const loki::gnss::SessionOptions& options)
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
    // Precise products are enough, the messages are not needed.
    for (const auto& line : resolveProductPaths(g, extraDays))
        if (line.rfind("nav_file", 0) != 0) LOKI_INFO("Input:   " + line);
    std::vector<std::string> missing;
    const auto               need = [&missing](const std::string& key, const std::string& path) {
        std::error_code ec;
        if (path.empty()) missing.push_back(key + " (not set, not found)");
        else if (!std::filesystem::is_regular_file(path, ec)) missing.push_back(key + " = " + path);
    };
    if (!obs) need("gnss.obs_file", g.obsFile);
    need("gnss.ppp.sp3_file", g.ppp.sp3File);
    need("gnss.ppp.clk_file", g.ppp.clkFile);
    for (const auto& d : g.extraDays) {
        need("gnss.ppp.sp3_file of " + std::to_string(d.year) + "/" + std::to_string(d.doy), d.sp3File);
        need("gnss.ppp.clk_file of " + std::to_string(d.year) + "/" + std::to_string(d.doy), d.clkFile);
    }
    if (!missing.empty()) {
        std::string text = "Missing input files:";
        for (const auto& m : missing) text += "\n  " + m;
        throw loki::FileNotFoundException(text + "\nRun with --download. Precise orbits come out 1 to 2 weeks after the day.");
    }
    if (!obs) obs = loadObservations(g, cfg.workspace);

    TropoInputs in;
    in.obs = &*obs;
    if (!cfg.tropo.meteo.file.empty()) in.meteo.emplace(cfg.tropo.meteo.file);
    const bool                     given = !cfg.tropo.referenceFiles.empty();
    const std::vector<std::string> names{g.download.stationId, g.station, obs->receiver.markerName};
    for (const auto& file : given ? cfg.tropo.referenceFiles : findReferences(g, extraDays)) {
        TropoReference r = readTropoReference(file, names);
        if (!r.station.empty()) {
            LOKI_INFO("Official troposphere: " + file + ", station " + r.station);
            in.references.push_back(std::move(r));
        } else if (given) {
            throw loki::DataException("The station " + g.station + " is not in tropo.reference_file " + file);
        } else {
            LOKI_INFO("The station is not in " + file);
        }
    }
    in.products = loadPreciseProducts(g);
    TropoAnalyzer(cfg).run(std::move(in));
    return EXIT_SUCCESS;
}

} // namespace

int loki::cmd::tropo(int argc, char* argv[])
{
    std::vector<const char*> args(argv, argv + argc);
    const auto               options = loki::gnss::takeSessionOptions(args);
    if (options.bad) return EXIT_FAILURE;
    return loki::app::run(static_cast<int>(args.size()), args.data(), SPEC, loki::TropoConfigLoader::load,
        [&options](loki::TropoAppConfig& cfg) { return compute(cfg, options); });
}
