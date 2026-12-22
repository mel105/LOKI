#pragma once

#include "loki/core/config.hpp"
#include "loki/core/exceptions.hpp"
#include "loki/core/logger.hpp"
#include "loki/io/loader.hpp"

#include <cstdlib>
#include <exception>
#include <filesystem>
#include <iostream>
#include <string>
#include <type_traits>
#include <vector>

namespace loki::app {

/**
 * @brief Static description of one LOKI command-line program.
 *
 * Used for the help text, the version line, the log file prefix and the
 * start/finish log messages. Every program in apps/ fills one AppSpec.
 */
struct AppSpec {
    /// Program name; log file prefix and name in the usage line (e.g. "loki_filter").
    std::string name{};
    /// Name in the version line and in log messages; empty means name.
    std::string displayName{};
    /// One-line description shown after the version in the help header.
    std::string description{};
    /// Config file used when no path is given on the command line.
    std::filesystem::path defaultConfig{};
    /// Extra help text printed after the option list (may be empty).
    std::string extraHelp{};

    /// Returns displayName, or name when displayName is empty.
    [[nodiscard]] const std::string& label() const noexcept
    {
        return displayName.empty() ? name : displayName;
    }
};

/**
 * @brief Parsed command line shared by all LOKI programs.
 */
struct CliArgs {
    bool                  showHelp   {false};
    bool                  showVersion{false};
    std::filesystem::path configPath;
};

/**
 * @brief Parses the common command line: <config.json> [--help|-h] [--version|-v].
 *
 * Unknown options are reported on stderr and ignored. The last positional
 * argument is the config path; spec.defaultConfig is used when none is given.
 */
[[nodiscard]] CliArgs parseArgs(int argc, const char* const argv[], const AppSpec& spec);

/// Prints the help text of the program to stdout.
void printHelp(const AppSpec& spec);

/// Prints "<label> <version>" to stdout.
void printVersion(const AppSpec& spec);

/**
 * @brief Initialises the default logger, logs the start lines and creates
 *        the OUTPUT directories (LOG, CSV, IMG, PROTOCOLS).
 *
 * @return EXIT_SUCCESS, or EXIT_FAILURE after reporting the error.
 */
[[nodiscard]] int startRun(const AppSpec& spec, const AppConfig& cfg,
                           const std::filesystem::path& configPath);

/**
 * @brief Loads all time series files of cfg.input via DataManager and logs
 *        one line per file and per series.
 *
 * @throws LOKIException from DataManager on load failure.
 */
[[nodiscard]] std::vector<LoadResult> loadTimeSeries(const AppConfig& cfg);

/**
 * @brief Logs descriptive statistics of every loaded series when
 *        cfg.stats.enabled is set. A failure is logged and not rethrown.
 */
void logDescriptiveStats(const AppConfig& cfg, const std::vector<LoadResult>& data);

/// Dataset name for output files: the input file stem, or "data" when empty.
[[nodiscard]] std::string datasetName(const std::filesystem::path& file);

/**
 * @brief Calls fn(series, datasetName) for every series of every file.
 *
 * A LOKIException thrown by fn is logged as
 * "<what> failed for '<component>': <message>" and the loop continues.
 */
template <typename Fn>
void forEachSeries(const std::vector<LoadResult>& data, const std::string& what, Fn&& fn)
{
    for (const auto& r : data) {
        const std::string dataset = datasetName(r.filePath);
        for (const TimeSeries& ts : r.series) {
            try {
                fn(ts, dataset);
            } catch (const LOKIException& ex) {
                LOKI_ERROR(what + " failed for '" + ts.metadata().componentName
                           + "': " + ex.what());
            }
        }
    }
}

/**
 * @brief Runs a LOKI program: command line, config, logger, output
 *        directories, then body(cfg).
 *
 * @param load  Callable path -> Config (the module's XxxConfigLoader::load).
 * @param body  Callable Config& -> int with the program's own work.
 * @return Exit code: EXIT_SUCCESS, or EXIT_FAILURE on any reported error.
 *
 * Exceptions escaping body are logged and turned into EXIT_FAILURE.
 * "<label> finished successfully." is logged when body returns EXIT_SUCCESS.
 */
template <typename Load, typename Body>
int run(int argc, const char* const argv[], const AppSpec& spec, Load&& load, Body&& body)
{
    const CliArgs args = parseArgs(argc, argv, spec);
    if (args.showHelp)    { printHelp(spec);    return EXIT_SUCCESS; }
    if (args.showVersion) { printVersion(spec); return EXIT_SUCCESS; }

    using Config = std::remove_cvref_t<std::invoke_result_t<Load&, const std::filesystem::path&>>;
    static_assert(std::is_base_of_v<AppConfig, Config>,
                  "loki::app::run: the loader must return a struct derived from AppConfig");

    Config config;
    try {
        config = load(args.configPath);
    } catch (const LOKIException& ex) {
        std::cerr << "[LOKI ERROR] " << ex.what() << "\n";
        return EXIT_FAILURE;
    }

    if (startRun(spec, config, args.configPath) != EXIT_SUCCESS) return EXIT_FAILURE;

    int rc = EXIT_FAILURE;
    try {
        rc = body(config);
    } catch (const LOKIException& ex) {
        LOKI_ERROR(spec.label() + " failed: " + ex.what());
        return EXIT_FAILURE;
    } catch (const std::exception& ex) {
        LOKI_ERROR(std::string("Unexpected error: ") + ex.what());
        return EXIT_FAILURE;
    }

    if (rc == EXIT_SUCCESS) LOKI_INFO(spec.label() + " finished successfully.");
    return rc;
}

} // namespace loki::app
