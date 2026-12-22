#include <loki/app/appRunner.hpp>

#include <catch2/catch_test_macros.hpp>

#include <cstdlib>
#include <filesystem>
#include <string>

using namespace loki;

namespace {

const app::AppSpec SPEC{
    .name          = "loki_test",
    .description   = "Test program",
    .defaultConfig = "config/test.json"
};

} // namespace

TEST_CASE("parseArgs uses the default config without arguments", "[app]")
{
    const char* argv[] = {"loki_test"};
    const app::CliArgs a = app::parseArgs(1, argv, SPEC);
    CHECK_FALSE(a.showHelp);
    CHECK_FALSE(a.showVersion);
    CHECK(a.configPath == std::filesystem::path("config/test.json"));
}

TEST_CASE("parseArgs reads config path, help and version flags", "[app]")
{
    const char* argv[] = {"loki_test", "my.json", "-h", "--version", "--unknown"};
    const app::CliArgs a = app::parseArgs(5, argv, SPEC);
    CHECK(a.showHelp);
    CHECK(a.showVersion);
    CHECK(a.configPath == std::filesystem::path("my.json"));
}

TEST_CASE("AppSpec label falls back to name", "[app]")
{
    CHECK(SPEC.label() == "loki_test");
    app::AppSpec s = SPEC;
    s.displayName = "LOKI";
    CHECK(s.label() == "LOKI");
}

TEST_CASE("datasetName returns the file stem or 'data'", "[app]")
{
    CHECK(app::datasetName("INPUT/series.txt") == "series");
    CHECK(app::datasetName("") == "data");
}

TEST_CASE("run returns failure for a missing config without calling the body", "[app]")
{
    const char* argv[] = {"loki_test", "does_not_exist.json"};
    bool called = false;
    const int rc = app::run(2, argv, SPEC,
        [](const std::filesystem::path& p) -> AppConfig {
            throw FileNotFoundException("missing: " + p.string());
        },
        [&](AppConfig&) { called = true; return EXIT_SUCCESS; });
    CHECK(rc == EXIT_FAILURE);
    CHECK_FALSE(called);
}

TEST_CASE("run handles --help without loading the config", "[app]")
{
    const char* argv[] = {"loki_test", "--help"};
    bool loaded = false;
    const int rc = app::run(2, argv, SPEC,
        [&](const std::filesystem::path&) { loaded = true; return AppConfig{}; },
        [](AppConfig&) { return EXIT_FAILURE; });
    CHECK(rc == EXIT_SUCCESS);
    CHECK_FALSE(loaded);
}
