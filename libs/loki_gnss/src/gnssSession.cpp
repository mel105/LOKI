#include <loki/gnss/gnssSession.hpp>

#include <loki/core/exceptions.hpp>
#include <loki/core/logger.hpp>
#include <loki/gnss/antexParser.hpp>
#include <loki/gnss/clkParser.hpp>
#include <loki/gnss/gnssDownloader.hpp>
#include <loki/gnss/ionexFile.hpp>
#include <loki/gnss/rinexNavParser.hpp>
#include <loki/gnss/rinexObsParser.hpp>
#include <loki/gnss/sessionMerge.hpp>
#include <loki/gnss/sp3Parser.hpp>

#include <algorithm>
#include <cstdlib>
#include <iostream>
#include <string_view>
#include <system_error>
#include <utility>

using namespace loki;

namespace loki::gnss {

namespace fs = std::filesystem;

namespace {

/// Returns the CRX2RNX binary to use, or an empty string when none is found.
/// Tries the configured path, then <workspace>/tools/hatanaka/CRX2RNX, then
/// tools/hatanaka/CRX2RNX in $LOKI_ROOT (set by LOKI Studio, needed when the
/// programs run on another PC than they were built on) and in the LOKI source
/// tree this binary was built from.
std::string findCrx2rnx(const std::string& configured,
                               const fs::path& workspace,
                               std::vector<std::string>& tried)
{
    std::vector<fs::path> bases{
        configured, workspace / "tools" / "hatanaka" / "CRX2RNX"};
    if (const char* root = std::getenv("LOKI_ROOT"); root != nullptr && *root != '\0')
        bases.push_back(fs::path(root) / "tools" / "hatanaka" / "CRX2RNX");
#ifdef LOKI_SOURCE_DIR
    bases.push_back(fs::path(LOKI_SOURCE_DIR) / "tools" / "hatanaka" / "CRX2RNX");
#endif
    std::error_code ec;
    for (const auto& b : bases) {
#ifdef _WIN32
        const fs::path exe = b.string() + ".exe";
        tried.push_back(exe.string());
        if (fs::is_regular_file(exe, ec)) return b.string();
#else
        tried.push_back(b.string());
        if (fs::is_regular_file(b, ec)) return b.string();
#endif
    }
    return {};
}

bool endsWith(const std::string& s, std::string_view suffix)
{
    return s.size() >= suffix.size()
        && s.compare(s.size() - suffix.size(), suffix.size(), suffix) == 0;
}

} // namespace

// =============================================================================
//  Command line
// =============================================================================

SessionOptions takeSessionOptions(std::vector<const char*>& args)
{
    SessionOptions o;
    const std::string program = args.empty() ? std::string("loki_gnss")
                                             : fs::path(args.front()).stem().string();
    std::vector<const char*> rest;
    for (std::size_t i = 0; i < args.size(); ++i) {
        const std::string_view arg(args[i]);
        const auto value = [&](std::optional<std::string>& dst) {
            if (i + 1 >= args.size()) {
                std::cerr << "[" << program << "] Option " << arg << " needs a value.\n";
                o.bad = true;
                return;
            }
            dst = args[++i];
        };
        if      (arg == "--download")      { o.download = true; }
        else if (arg == "--download-only") { o.download = true; o.downloadOnly = true; }
        else if (arg == "--dry-run")       { o.dryRun = true; }
        else if (arg == "--station")       { value(o.station); }
        else if (arg == "--date")          { value(o.date); }
        else                               { rest.push_back(args[i]); }
    }
    if (o.dryRun && !o.download) {
        std::cerr << "[" << program << "] --dry-run is only valid with --download.\n";
        o.bad = true;
    }
    args = std::move(rest);
    return o;
}

void applySessionOptions(const SessionOptions& options, GnssConfig& cfg)
{
    if (!options.station && !options.date) return;
    if (options.station) {
        cfg.station = *options.station;
        if (cfg.station.size() == 9) cfg.download.stationId = cfg.station;
        else                         cfg.download.stationId.clear();
    }
    if (options.date) {
        const auto d = ProductDate::fromIsoDate(*options.date);
        cfg.year = d.year;
        cfg.doy  = d.doy;
    }
    cfg.navFile.clear();
    cfg.obsFile.clear();
    cfg.obsFiles.clear();
    cfg.ppp.sp3File.clear();
    cfg.ppp.clkFile.clear();
    cfg.ppp.osbFile.clear();
    cfg.corrections.ionexFiles.clear();
}

// =============================================================================
//  Input files
// =============================================================================

ObsFile loadObservations(GnssConfig& g, const std::filesystem::path& workspace)
{
    const std::vector<std::string> files =
        g.obsFiles.empty() ? std::vector<std::string>{g.obsFile} : g.obsFiles;

    const bool hatanaka = std::any_of(files.begin(), files.end(), [](const std::string& f) {
        return endsWith(f, ".crx") || endsWith(f, ".crx.gz");
    });
    if (hatanaka) {
        std::vector<std::string> tried;
        const std::string crx = findCrx2rnx(g.crx2rnxPath, workspace, tried);
        if (crx.empty()) {
            std::string where;
            for (const auto& t : tried) where += "\n    " + t;
            throw FileNotFoundException(
                "CRX2RNX (Hatanaka decompressor) not found. Tried:" + where
                + "\n  Download RNXCMP from https://terras.gsi.go.jp/ja/crx2rnx.html"
                  " and copy CRX2RNX (Windows: CRX2RNX.exe) to one of these paths,"
                  " or set gnss.crx2rnx_path.");
        }
        g.crx2rnxPath = crx;
    }

    RinexObsParser::Config obsCfg;
    obsCfg.crx2rnxPath = g.crx2rnxPath;
    const RinexObsParser parser(obsCfg);
    std::vector<ObsFile> parts;
    for (const auto& f : files) {
        LOKI_INFO("Parsing OBS: " + f);
        parts.push_back(parser.parseGz(f));
        LOKI_INFO("OBS: " + std::to_string(parts.back().epochs.size()) + " epochs.");
    }
    if (parts.size() == 1) return std::move(parts.front());
    ObsFile obs = mergeObsFiles(std::move(parts));
    LOKI_INFO("OBS: " + std::to_string(obs.epochs.size()) + " epochs in "
              + std::to_string(files.size()) + " files.");
    return obs;
}

NavFile loadNavigation(const GnssConfig& cfg)
{
    const RinexNavParser parser;
    LOKI_INFO("Parsing NAV: " + cfg.navFile);
    NavFile nav = parser.parseGz(cfg.navFile);
    for (const auto& d : cfg.extraDays) {
        LOKI_INFO("Parsing NAV: " + d.navFile);
        appendNav(nav, parser.parseGz(d.navFile));
    }
    LOKI_INFO("NAV: GPS=" + std::to_string(nav.gpsEph.size())
              + " GAL=" + std::to_string(nav.galEph.size())
              + " GLO=" + std::to_string(nav.gloEph.size())
              + " BDS=" + std::to_string(nav.bdsEph.size()));
    return nav;
}

std::vector<std::string> findIonexFiles(const GnssConfig& cfg, const std::vector<ProductDate>& extraDays)
{
    std::vector<std::string> files;
    const auto take = [&files](const GnssConfig& g) {
        const auto found = makeCatalog(g).findLocal(GnssProduct::ION);
        if (!found.empty()) files.push_back(found.generic_string());
    };
    GnssConfig day = cfg;
    try {
        take(day);
        for (const auto& d : extraDays) {
            day.year = d.year;
            day.doy  = d.doy;
            take(day);
        }
    } catch (const ConfigException& ex) {
        LOKI_WARNING(std::string("Lookup of maps skipped: ") + ex.what());
    }
    return files;
}

std::optional<IonexFile> readIonexFiles(const std::vector<std::string>& files)
{
    std::optional<IonexFile> maps;
    for (const auto& file : files) {
        LOKI_INFO("Parsing IONEX: " + file);
        IonexFile next = readIonex(file);
        if (maps) appendIonex(*maps, next);
        else maps = std::move(next);
    }
    return maps;
}

Sp3File loadOrbits(const GnssConfig& cfg)
{
    const Sp3Parser parser;
    LOKI_INFO("Parsing SP3: " + cfg.ppp.sp3File);
    Sp3File sp3 = parser.parseGz(cfg.ppp.sp3File);
    for (const auto& d : cfg.extraDays) {
        if (d.sp3File.empty()) continue;
        LOKI_INFO("Parsing SP3: " + d.sp3File);
        appendSp3(sp3, parser.parseGz(d.sp3File));
    }
    return sp3;
}

ClkFile loadClocks(const GnssConfig& cfg)
{
    const ClkParser parser;
    LOKI_INFO("Parsing CLK: " + cfg.ppp.clkFile);
    ClkFile clk = parser.parseGz(cfg.ppp.clkFile);
    for (const auto& d : cfg.extraDays) {
        if (d.clkFile.empty()) continue;
        LOKI_INFO("Parsing CLK: " + d.clkFile);
        appendClk(clk, parser.parseGz(d.clkFile));
    }
    return clk;
}

PreciseProducts loadPreciseProducts(const GnssConfig& cfg)
{
    const GnssPppConfig& pppCfg = cfg.ppp;

    PreciseProducts out;
    Sp3File sp3 = loadOrbits(cfg);
    ClkFile clk = loadClocks(cfg);

    LOKI_INFO("PPP: SP3 epochs: " + std::to_string(sp3.epochs.size())
              + "  CLK records: " + std::to_string(clk.records.size()));

    // Load OSB (Observable-Specific Biases).
    if (!pppCfg.osbFile.empty()) {
        try {
            ObsBiasParser osbParser;
            out.osb = osbParser.parseGz(pppCfg.osbFile);
            LOKI_INFO("PPP: OSB records: " + std::to_string(out.osb.records.size()));
        } catch (const LOKIException& ex) {
            LOKI_WARNING("PPP: OSB load failed: " + std::string(ex.what())
                         + " -- proceeding without bias correction.");
        }
    }

    // Load ANTEX for satellite PCO corrections.
    if (!pppCfg.antexFile.empty()) {
        try {
            AntexParser antexParser;
            out.antex = antexParser.parse(pppCfg.antexFile);
            // Count satellite antenna entries for diagnostics.
            std::size_t nSat = 0;
            for (const auto& a : out.antex.antennas)
                if (a.satellite) ++nSat;
            LOKI_INFO("PPP: ANTEX loaded: " + std::to_string(out.antex.antennas.size())
                      + " entries (" + std::to_string(nSat) + " satellite).");
        } catch (const LOKIException& ex) {
            LOKI_WARNING("PPP: ANTEX load failed: " + std::string(ex.what())
                         + " -- proceeding without PCO correction.");
        }
    }

    out.orbit = std::make_shared<Sp3Orbit>(std::move(sp3), std::move(clk));
    return out;
}

PppSolverConfig pppSolverConfig(const GnssConfig& cfg, const PreciseProducts& products)
{
    PppSolverConfig solverCfg;
    solverCfg.constellations = cfg.constellations;
    solverCfg.elevMaskDeg    = cfg.elevationMaskDeg;
    solverCfg.phaseWindup    = cfg.corrections.phaseWindup;
    solverCfg.pcoPcv         = cfg.corrections.pcoPcv;
    solverCfg.solidTides     = cfg.corrections.solidTides;
    solverCfg.applyOsb       = !products.osb.records.empty();
    return solverCfg;
}

std::vector<ProductDate> takeDates(GnssConfig& cfg, const ObsFile& obs)
{
    const auto days = observedDays(obs);
    if (days.empty()) throw DataException("The OBS file contains no epochs.");
    if (cfg.year != days.front().year || cfg.doy != days.front().doy) {
        cfg.year = days.front().year;
        cfg.doy  = days.front().doy;
        LOKI_INFO("Date:    " + std::to_string(cfg.year) + "/" + std::to_string(cfg.doy)
                  + " taken from the OBS file.");
    }
    return {days.begin() + 1, days.end()};
}

bool downloadInputs(const GnssConfig& cfg, const std::vector<ProductDate>& extraDays,
                    bool dryRun)
{
    std::vector<GnssConfig> days{cfg};
    for (const auto& d : extraDays) {
        GnssConfig c = cfg;
        c.year = d.year;
        c.doy  = d.doy;
        // Biases and antennas are taken from the first day.
        if (c.download.products.empty())
            c.download.products = c.ppp.enabled ? std::vector<std::string>{"nav", "sp3", "clk"}
                                                : std::vector<std::string>{"nav"};
        if (cfg.download.products.empty() && needsIonexMaps(c)) c.download.products.push_back("ion");
        days.push_back(std::move(c));
    }
    std::size_t total = 0, failed = 0;
    for (const auto& c : days) {
        for (const auto& o : GnssDownloader(c).run(dryRun)) {
            ++total;
            if (o.status == DownloadOutcome::Status::FAILED) ++failed;
        }
    }
    LOKI_INFO("Download: " + std::to_string(total - failed) + " of " + std::to_string(total)
              + " files available.");
    return failed == 0;
}

} // namespace loki::gnss
