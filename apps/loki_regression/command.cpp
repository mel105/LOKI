#include <commands.hpp>

#include <loki/app/appRunner.hpp>
#include <loki/regression/regressionAnalyzer.hpp>
#include <loki/regression/regressionConfigLoader.hpp>

#include <cstdlib>
#include <string>

namespace {

const loki::app::AppSpec SPEC{
    .name          = "loki_regression",
    .description   = "Regression analysis pipeline",
    .defaultConfig = "config/regression.json",
};

} // namespace

int loki::cmd::regression(int argc, char* argv[])
{
    return loki::app::run(argc, argv, SPEC, loki::RegressionConfigLoader::load,
        [](loki::RegressionAppConfig& cfg) {
            const auto data = loki::app::loadTimeSeries(cfg);
            loki::app::logDescriptiveStats(cfg, data);

            const loki::regression::RegressionAnalyzer analyzer{cfg};
            loki::app::forEachSeries(data, "Regression",
                [&](const loki::TimeSeries& ts, const std::string& /*dataset*/) {
                    analyzer.run(ts);
                });
            return EXIT_SUCCESS;
        });
}
