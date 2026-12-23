#include <commands.hpp>

#include <loki/app/appRunner.hpp>
#include <loki/stationarity/stationarityConfigLoader.hpp>
#include <loki/stationarity/stationarityPipeline.hpp>

#include <cstdlib>
#include <string>

namespace {

const loki::app::AppSpec SPEC{
    .name          = "loki_stationarity",
    .description   = "Stationarity analysis pipeline (ADF, KPSS, PP)",
    .defaultConfig = "config/stationarity.json",
};

} // namespace

int loki::cmd::stationarity(int argc, char* argv[])
{
    return loki::app::run(argc, argv, SPEC, loki::StationarityConfigLoader::load,
        [](loki::StationarityAppConfig& cfg) {
            const auto data = loki::app::loadTimeSeries(cfg);
            loki::app::logDescriptiveStats(cfg, data);

            const loki::stationarity::StationarityPipeline pipeline{cfg};
            loki::app::forEachSeries(data, "Stationarity pipeline",
                [&](const loki::TimeSeries& ts, const std::string& /*dataset*/) {
                    pipeline.run(ts);
                });
            return EXIT_SUCCESS;
        });
}
