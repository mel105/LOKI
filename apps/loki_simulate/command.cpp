#include <commands.hpp>

#include <loki/app/appRunner.hpp>
#include <loki/simulate/simulateAnalyzer.hpp>
#include <loki/simulate/simulateConfigLoader.hpp>

#include <cstdlib>
#include <string>

namespace {

const loki::app::AppSpec SPEC{
    .name          = "loki_simulate",
    .description   = "Synthetic time series generation and parametric bootstrap",
    .defaultConfig = "config/simulate.json",
    .extraHelp     =
        "\nModes (set via config JSON 'simulate.mode'):\n"
        "  synthetic  -- Generate realizations from ARIMA/Kalman parameters.\n"
        "                No input data required.\n"
        "  bootstrap  -- Fit model on input data, generate B replicas,\n"
        "                compute bootstrap CIs for key parameters.\n"
};

} // namespace

int loki::cmd::simulate(int argc, char* argv[])
{
    return loki::app::run(argc, argv, SPEC, loki::SimulateConfigLoader::load,
        [](loki::SimulateAppConfig& cfg) {
            LOKI_INFO("Mode:      " + cfg.simulate.mode);
            LOKI_INFO("Model:     " + cfg.simulate.model);

            loki::simulate::SimulateAnalyzer analyzer{cfg};

            // Synthetic mode needs no input data.
            if (cfg.simulate.mode == "synthetic") {
                analyzer.runSynthetic("synthetic");
                return EXIT_SUCCESS;
            }
            if (cfg.simulate.mode != "bootstrap") {
                LOKI_ERROR("simulate.mode must be 'synthetic' or 'bootstrap', got '"
                           + cfg.simulate.mode + "'.");
                return EXIT_FAILURE;
            }

            const auto data = loki::app::loadTimeSeries(cfg);
            if (data.empty()) {
                LOKI_WARNING("No data loaded -- nothing to do.");
                return EXIT_SUCCESS;
            }
            loki::app::forEachSeries(data, "Simulation",
                [&](const loki::TimeSeries& ts, const std::string& dataset) {
                    analyzer.run(ts, dataset);
                });
            return EXIT_SUCCESS;
        });
}
