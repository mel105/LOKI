#include <commands.hpp>

#include <loki/app/appRunner.hpp>
#include <loki/core/exceptions.hpp>
#include <loki/geodesy/coordTransform.hpp>
#include <loki/gnss/cdsClient.hpp>
#include <loki/gnss/combineAnalyzer.hpp>
#include <loki/gnss/gnssProductCatalog.hpp>
#include <loki/gnss/gnssSession.hpp>
#include <loki/gnss/tropoAnalyzer.hpp>
#include <loki/gnss/tropoConfigLoader.hpp>
#include <loki/gnss/weatherProfile.hpp>
#include <loki/math/ellipsoid.hpp>

#include <algorithm>
#include <cstdlib>
#include <optional>
#include <string>
#include <system_error>
#include <utility>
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
        "tropo.meteo.file or the weather model ERA5 (tropo.era5) also the hydrostatic and wet\n"
        "delay and the water vapour (IWV). --download gets ERA5 for the station too when the\n"
        "key of a free account of the Copernicus Climate Data Store is in the file .cdsapirc\n"
        "in your home folder (https://cds.climate.copernicus.eu/how-to-api).\n"
        "The result is compared with the official solutions of EUREF and CODE when their\n"
        "files are given (tropo.reference_file) or found.\n"
        "\ntropo.task = combine: maps of the delays and water vapour over an area from the weekly file\n"
        "of EUREF and ERA5, and the delays at own points (tropo.combine). Needs only gnss.year and\n"
        "gnss.doy or --date, no observations. --download gets both files.\n"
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

/// Latitude and longitude of the station from the header of the observations [deg].
std::pair<double, double> markerPlace(const loki::gnss::ObsFile& obs)
{
    const auto& r = obs.receiver;
    if (r.approxX == 0.0 && r.approxY == 0.0 && r.approxZ == 0.0)
        throw loki::DataException("The observations have no approximate position, ERA5 needs the place.");
    const auto place = loki::geodesy::ecef2geod({r.approxX, r.approxY, r.approxZ},
                                                loki::math::makeEllipsoid(loki::math::EllipsoidModel::WGS84));
    return {place.lat, place.lon};
}

/// What to ask the Climate Data Store for: the days of the observations and the morning after them.
loki::gnss::Era5Request era5Request(const loki::gnss::ObsFile& obs)
{
    using namespace loki::gnss;
    if (obs.epochs.empty()) throw loki::DataException("There are no observations.");
    const auto place = markerPlace(obs);
    const auto day   = [](const ObsEpoch& e) { return ProductDate::gpsDayNumber(e.time.week, e.time.sow); };
    return {place.first, place.second, ProductDate::fromGpsDayNumber(day(obs.epochs.front())),
            ProductDate::fromGpsDayNumber(day(obs.epochs.back()) + 1)};
}

/// Local file of a profile of ERA5.
std::filesystem::path era5Path(const loki::GnssConfig& g, const loki::gnss::Era5Request& request)
{
    return std::filesystem::path(g.download.dataDir) / "era5" / std::to_string(request.first.year) / request.fileName();
}

/// Gets a file of ERA5 when it is not here yet. False = an attempt failed.
bool downloadEra5(const loki::GnssConfig& g, const loki::gnss::CdsRequest& request, const std::filesystem::path& dest,
                  bool dryRun)
{
    using namespace loki::gnss;
    std::error_code ec;
    if (std::filesystem::is_regular_file(dest, ec) && !g.download.overwrite) return true;
    try {
        const CdsAccess access = findCdsAccess();
        if (access.key.empty()) {
            LOKI_WARNING("The weather model ERA5 was not downloaded: there is no file .cdsapirc in your home folder. "
                         "How to make it: https://cds.climate.copernicus.eu/how-to-api");
            return true;
        }
        if (dryRun) {
            LOKI_INFO("Would download ERA5 to " + dest.generic_string());
            return true;
        }
        CdsClient(access).download(request, dest);
        LOKI_INFO("Downloaded ERA5: " + dest.generic_string());
        return true;
    } catch (const loki::LOKIException& e) {
        LOKI_WARNING(std::string("The weather model ERA5 was not downloaded. ") + e.what());
        return false;
    }
}

/// Profile of ERA5 from the config, or the downloaded one.
std::optional<loki::gnss::WeatherProfile> loadEra5(loki::TropoAppConfig& cfg, const loki::gnss::ObsFile& obs)
{
    auto& era5 = cfg.tropo.era5;
    if (!era5.enabled) return std::nullopt;
    if (!era5.file.empty()) return loki::gnss::WeatherProfile(era5.file);
    const std::string found = era5Path(cfg.gnss, era5Request(obs)).generic_string();
    std::error_code   ec;
    if (!std::filesystem::is_regular_file(found, ec)) return std::nullopt;
    try {
        loki::gnss::WeatherProfile profile(found);
        LOKI_INFO("Input:   tropo.era5.file = " + found);
        era5.file = found;
        return profile;
    } catch (const loki::LOKIException& e) {
        LOKI_WARNING(std::string("The downloaded ERA5 is not used. ") + e.what());
        return std::nullopt;
    }
}

/// Task "combine": a network of stations and ERA5 over an area.
int combine(loki::TropoAppConfig& cfg, const loki::gnss::SessionOptions& options)
{
    using namespace loki::gnss;
    loki::GnssConfig&         g = cfg.gnss;
    loki::TropoCombineConfig& c = cfg.tropo.combine;
    applySessionOptions(options, g);
    // The catalog of products wants a station, but the file of the network is the same for all.
    constexpr std::size_t SHORT_NAME = 4;
    if (g.station.size() < SHORT_NAME) g.station = "AREA";
    const ProductDate     day = ProductDate::fromYearDoy(g.year, g.doy);
    const Era5AreaRequest area{c.northDeg, c.westDeg, c.southDeg, c.eastDeg, day,
                               ProductDate::fromGpsDayNumber(7LL * day.gpsWeek + day.gpsDow + 1)};
    const std::filesystem::path folder = std::filesystem::path(g.download.dataDir) / "era5";
    const auto levels = folder / std::to_string(day.year) / area.levelsFileName(), terrain = folder / area.terrainFileName();
    if (options.download) {
        bool complete = c.networkFile.empty() ? downloadInputs(g, {}, options.dryRun) : true;
        if (c.era5File.empty()) complete = downloadEra5(g, area.levels(), levels, options.dryRun) && complete;
        if (c.terrainFile.empty() && !c.mapHeightM)
            complete = downloadEra5(g, area.terrain(), terrain, options.dryRun) && complete;
        if (options.dryRun || options.downloadOnly) return complete ? EXIT_SUCCESS : EXIT_FAILURE;
    }
    std::vector<std::string> missing;
    const auto               take = [&missing](const std::string& key, std::string& file, const std::string& found, bool needed) {
        std::error_code ec;
        const bool      given = !file.empty();
        if (!given && !found.empty() && std::filesystem::is_regular_file(found, ec)) {
            file = found;
            LOKI_INFO("Input:   " + key + " = " + file);
        }
        if (given ? !std::filesystem::is_regular_file(file, ec) : file.empty() && needed)
            missing.push_back(key + (given ? " = " + file : " (not set, not found)"));
    };
    take("tropo.combine.network_file", c.networkFile,
         makeCatalog(g).findLocal(GnssProduct::TRO, TRO_EUREF).generic_string(), true);
    take("tropo.combine.era5_file", c.era5File, levels.generic_string(), true);
    take("tropo.combine.terrain_file", c.terrainFile, terrain.generic_string(), false);
    take("tropo.combine.points_file", c.pointsFile, "", false);
    if (!missing.empty()) {
        std::string text = "Missing input files:";
        for (const auto& m : missing) text += "\n  " + m;
        throw loki::FileNotFoundException(text + "\nRun with --download. ERA5 comes out about 5 days after the day, "
                                                 "the file of EUREF after the end of its week.");
    }
    CombineAnalyzer(cfg).run();
    return EXIT_SUCCESS;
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
        const auto downloadPoint = [&](const ObsFile& o) {
            const Era5Request request = era5Request(o);
            return downloadEra5(g, request.request(), era5Path(g, request), options.dryRun);
        };
        bool complete = downloadInputs(g, extraDays, options.dryRun);
        if (cfg.tropo.era5.enabled && cfg.tropo.era5.file.empty()) {
            // The place and the days are in the observations.
            if (!obs) {
                loki::GnssConfig found = g;
                resolveProductPaths(found, extraDays);
                std::error_code ec;
                if (std::filesystem::is_regular_file(found.obsFile, ec)) {
                    g.obsFile = found.obsFile;
                    obs       = loadObservations(g, cfg.workspace);
                }
            }
            if (obs) complete = downloadPoint(*obs) && complete;
            else LOKI_INFO("ERA5 is downloaded when the observations are here.");
        }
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
    in.era5 = loadEra5(cfg, *obs);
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
        [&options](loki::TropoAppConfig& cfg) {
            return cfg.tropo.task == "combine" ? combine(cfg, options) : compute(cfg, options);
        });
}
