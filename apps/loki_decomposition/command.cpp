#include <commands.hpp>

#include <loki/app/appRunner.hpp>
#include <loki/decomposition/decompositionAnalyzer.hpp>
#include <loki/decomposition/decompositionConfigLoader.hpp>

#include <cstdlib>
#include <string>

namespace {

const loki::app::AppSpec SPEC{
    .name          = "loki_decomposition",
    .description   = "Classical and STL time series decomposition",
    .defaultConfig = "config/decomposition.json"
};

} // namespace

int loki::cmd::decomposition(int argc, char* argv[])
{
    return loki::app::run(argc, argv, SPEC, loki::DecompositionConfigLoader::load,
        [](loki::DecompositionAppConfig& cfg) {
            const auto data = loki::app::loadTimeSeries(cfg);
            if (data.empty()) {
                LOKI_WARNING("No data loaded -- nothing to do.");
                return EXIT_SUCCESS;
            }
            loki::DecompositionAnalyzer analyzer{cfg};
            loki::app::forEachSeries(data, "Decomposition",
                [&](const loki::TimeSeries& ts, const std::string& dataset) {
                    analyzer.run(ts, dataset);
                });
            return EXIT_SUCCESS;
        });
}
