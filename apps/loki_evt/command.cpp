#include <commands.hpp>

#include <loki/app/appRunner.hpp>
#include <loki/evt/evtAnalyzer.hpp>
#include <loki/evt/evtConfigLoader.hpp>

#include <cstdlib>
#include <string>

namespace {

const loki::app::AppSpec SPEC{
    .name          = "loki_evt",
    .description   = "Extreme Value Theory analysis (GPD/GEV, return levels)",
    .defaultConfig = "config/evt.json"
};

} // namespace

int loki::cmd::evt(int argc, char* argv[])
{
    return loki::app::run(argc, argv, SPEC, loki::EvtConfigLoader::load,
        [](loki::EvtAppConfig& cfg) {
            const auto data = loki::app::loadTimeSeries(cfg);
            if (data.empty()) {
                LOKI_WARNING("No data loaded -- nothing to do.");
                return EXIT_SUCCESS;
            }
            loki::evt::EvtAnalyzer analyzer{cfg};
            loki::app::forEachSeries(data, "EVT analysis",
                [&](const loki::TimeSeries& ts, const std::string& dataset) {
                    analyzer.run(ts, dataset);
                });
            return EXIT_SUCCESS;
        });
}
