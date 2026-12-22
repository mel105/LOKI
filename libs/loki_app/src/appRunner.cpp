#include "loki/app/appRunner.hpp"

#include "loki/core/version.hpp"
#include "loki/io/dataManager.hpp"
#include "loki/stats/descriptive.hpp"

#include <exception>
#include <filesystem>
#include <iostream>
#include <string>
#include <string_view>
#include <vector>

using namespace loki;

namespace loki::app {

CliArgs parseArgs(int argc, const char* const argv[], const AppSpec& spec)
{
    CliArgs args;
    args.configPath = spec.defaultConfig;
    for (int i = 1; i < argc; ++i) {
        const std::string_view arg(argv[i]);
        if      (arg == "--help"    || arg == "-h") { args.showHelp    = true; }
        else if (arg == "--version" || arg == "-v") { args.showVersion = true; }
        else if (!arg.empty() && arg[0] != '-')     { args.configPath  = argv[i]; }
        else {
            std::cerr << "[" << spec.label() << "] Unknown option: " << arg
                      << "  (use --help)\n";
        }
    }
    return args;
}

void printHelp(const AppSpec& spec)
{
    std::cout
        << spec.label() << " " << VERSION_STRING << " -- " << spec.description << "\n"
        << "\nUsage:\n"
        << "  " << spec.name << ".exe <config.json> [options]\n"
        << "\nOptions:\n"
        << "  --help     Show this message and exit.\n"
        << "  --version  Show version string and exit.\n"
        << spec.extraHelp;
}

void printVersion(const AppSpec& spec)
{
    std::cout << spec.label() << " " << VERSION_STRING << "\n";
}

int startRun(const AppSpec& spec, const AppConfig& cfg,
             const std::filesystem::path& configPath)
{
    try {
        Logger::initDefault(cfg.logDir, spec.name, cfg.output.logLevel);
    } catch (const LOKIException& ex) {
        std::cerr << "[LOKI ERROR] Cannot init logger: " << ex.what() << "\n";
        return EXIT_FAILURE;
    }

    LOKI_INFO(spec.label() + " " + std::string(VERSION_STRING) + " started.");
    LOKI_INFO("Config:    " + configPath.string());
    LOKI_INFO("Workspace: " + cfg.workspace.string());

    try {
        std::filesystem::create_directories(cfg.logDir);
        std::filesystem::create_directories(cfg.csvDir);
        std::filesystem::create_directories(cfg.imgDir);
        std::filesystem::create_directories(cfg.protocolsDir);
    } catch (const std::exception& ex) {
        LOKI_ERROR(std::string("Cannot create output directories: ") + ex.what());
        return EXIT_FAILURE;
    }
    return EXIT_SUCCESS;
}

std::vector<LoadResult> loadTimeSeries(const AppConfig& cfg)
{
    DataManager dm(cfg);
    std::vector<LoadResult> results = dm.load();
    for (const auto& r : results) {
        LOKI_INFO("Loaded: " + r.filePath.filename().string()
                  + "  lines=" + std::to_string(r.linesRead)
                  + "  skipped=" + std::to_string(r.linesSkipped));
        for (std::size_t i = 0; i < r.series.size(); ++i) {
            LOKI_INFO("  Series[" + std::to_string(i) + "] "
                      + r.columnNames[i]
                      + "  n=" + std::to_string(r.series[i].size()));
        }
    }
    return results;
}

void logDescriptiveStats(const AppConfig& cfg, const std::vector<LoadResult>& data)
{
    if (!cfg.stats.enabled) return;
    try {
        for (const auto& r : data) {
            for (const auto& ts : r.series) {
                std::vector<double> vals;
                vals.reserve(ts.size());
                for (const auto& obs : ts) vals.push_back(obs.value);
                const auto st = stats::summarize(vals, cfg.stats.nanPolicy, cfg.stats.hurst);
                LOKI_INFO(stats::formatSummary(st, ts.metadata().componentName));
            }
        }
    } catch (const LOKIException& ex) {
        LOKI_ERROR(std::string("Statistics failed: ") + ex.what());
    }
}

std::string datasetName(const std::filesystem::path& file)
{
    const std::string stem = file.stem().string();
    return stem.empty() ? std::string("data") : stem;
}

} // namespace loki::app
