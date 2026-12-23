#include <commands.hpp>

#include <loki/app/appRunner.hpp>
#include <loki/outlier/outlierAnalyzer.hpp>
#include <loki/outlier/outlierConfigLoader.hpp>

#include <cstdlib>
#include <string>

namespace {

const loki::app::AppSpec SPEC{
    .name          = "loki_outlier",
    .description   = "Outlier detection and removal pipeline",
    .defaultConfig = "config/outlier.json",
};

} // namespace

int loki::cmd::outlier(int argc, char* argv[])
{
    return loki::app::run(argc, argv, SPEC, loki::OutlierConfigLoader::load,
        [](loki::OutlierAppConfig& cfg) {
            const auto data = loki::app::loadTimeSeries(cfg);
            loki::app::logDescriptiveStats(cfg, data);

            const loki::outlier::OutlierAnalyzer analyzer{cfg};
            loki::app::forEachSeries(data, "Outlier pipeline",
                [&](const loki::TimeSeries& ts, const std::string& /*dataset*/) {
                    analyzer.run(ts);
                });
            return EXIT_SUCCESS;
        });
}
