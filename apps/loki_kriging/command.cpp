#include <commands.hpp>

#include <loki/app/appRunner.hpp>
#include <loki/kriging/krigingAnalyzer.hpp>
#include <loki/kriging/krigingConfigLoader.hpp>

#include <cstdlib>
#include <string>

namespace {

const loki::app::AppSpec SPEC{
    .name          = "loki_kriging",
    .description   = "Kriging interpolation and prediction for time series",
    .defaultConfig = "config/kriging.json",
    .extraHelp     =
        "\nModes (kriging.mode in config):\n"
        "  temporal   -- 1-D Kriging in time (implemented).\n"
        "  spatial    -- 2-D spatial Kriging (placeholder, not yet implemented).\n"
        "  space_time -- Space-time Kriging (placeholder, not yet implemented).\n"
        "\nMethods (kriging.method in config):\n"
        "  simple     -- known constant mean.\n"
        "  ordinary   -- unknown local mean (default).\n"
        "  universal  -- polynomial drift in time.\n"
};

} // namespace

int loki::cmd::kriging(int argc, char* argv[])
{
    return loki::app::run(argc, argv, SPEC, loki::KrigingConfigLoader::load,
        [](loki::KrigingAppConfig& cfg) {
            const auto data = loki::app::loadTimeSeries(cfg);
            if (data.empty()) {
                LOKI_WARNING("No data loaded -- nothing to do.");
                return EXIT_SUCCESS;
            }
            loki::kriging::KrigingAnalyzer analyzer{cfg};
            loki::app::forEachSeries(data, "Kriging analysis",
                [&](const loki::TimeSeries& ts, const std::string& dataset) {
                    analyzer.run(ts, dataset);
                });
            return EXIT_SUCCESS;
        });
}
