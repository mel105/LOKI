#include <commands.hpp>

#include <loki/app/appRunner.hpp>
#include <loki/homogeneity/homogeneityAnalyzer.hpp>
#include <loki/homogeneity/homogeneityConfigLoader.hpp>

#include <cstdlib>
#include <string>

namespace {

const loki::app::AppSpec SPEC{
    .name          = "loki_homogeneity",
    .description   = "Homogeneity analysis pipeline",
    .defaultConfig = "config/homogenization.json"
};

} // namespace

int loki::cmd::homogeneity(int argc, char* argv[])
{
    return loki::app::run(argc, argv, SPEC, loki::HomogeneityConfigLoader::load,
        [](loki::HomogeneityAppConfig& cfg) {
            const auto data = loki::app::loadTimeSeries(cfg);
            loki::app::logDescriptiveStats(cfg, data);
            loki::homogeneity::HomogeneityAnalyzer analyzer{cfg};
            loki::app::forEachSeries(data, "Homogeneity analysis",
                [&](const loki::TimeSeries& ts, const std::string& dataset) {
                    analyzer.run(ts, dataset);
                });
            return EXIT_SUCCESS;
        });
}
