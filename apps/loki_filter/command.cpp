#include <commands.hpp>

#include <loki/app/appRunner.hpp>
#include <loki/filter/filterAnalyzer.hpp>
#include <loki/filter/filterConfigLoader.hpp>

#include <cstdlib>
#include <string>

namespace {

const loki::app::AppSpec SPEC{
    .name          = "loki_filter",
    .description   = "Signal filtering pipeline",
    .defaultConfig = "config/filter.json"
};

} // namespace

int loki::cmd::filter(int argc, char* argv[])
{
    return loki::app::run(argc, argv, SPEC, loki::FilterConfigLoader::load,
        [](loki::FilterAppConfig& cfg) {
            const auto data = loki::app::loadTimeSeries(cfg);
            loki::app::logDescriptiveStats(cfg, data);
            loki::FilterAnalyzer analyzer{cfg};
            loki::app::forEachSeries(data, "Filter",
                [&](const loki::TimeSeries& ts, const std::string& dataset) {
                    analyzer.run(ts, dataset);
                });
            return EXIT_SUCCESS;
        });
}
