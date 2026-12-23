#include <commands.hpp>

#include <loki/app/appRunner.hpp>
#include <loki/arima/arimaConfigLoader.hpp>
#include <loki/arima/arimaPipeline.hpp>

#include <cstdlib>
#include <string>

namespace {

const loki::app::AppSpec SPEC{
    .name          = "loki_arima",
    .description   = "ARIMA/SARIMA modelling pipeline",
    .defaultConfig = "config/arima.json",
};

} // namespace

int loki::cmd::arima(int argc, char* argv[])
{
    return loki::app::run(argc, argv, SPEC, loki::ArimaConfigLoader::load,
        [](loki::ArimaAppConfig& cfg) {
            const auto data = loki::app::loadTimeSeries(cfg);
            loki::app::logDescriptiveStats(cfg, data);

            const loki::arima::ArimaPipeline pipeline{cfg};
            loki::app::forEachSeries(data, "ARIMA pipeline",
                [&](const loki::TimeSeries& ts, const std::string& /*dataset*/) {
                    pipeline.run(ts);
                });
            return EXIT_SUCCESS;
        });
}
