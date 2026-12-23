#include <commands.hpp>

#include <loki/app/appRunner.hpp>
#include <loki/qc/qcAnalyzer.hpp>
#include <loki/qc/qcConfigLoader.hpp>

#include <cstdlib>
#include <string>

namespace {

const loki::app::AppSpec SPEC{
    .name          = "loki_qc",
    .description   = "Quality control and diagnostic report for time series data",
    .defaultConfig = "config/qc.json"
};

} // namespace

int loki::cmd::qc(int argc, char* argv[])
{
    return loki::app::run(argc, argv, SPEC, loki::QcConfigLoader::load,
        [](loki::QcAppConfig& cfg) {
            const auto data = loki::app::loadTimeSeries(cfg);
            if (data.empty()) {
                LOKI_WARNING("No data loaded -- nothing to do.");
                return EXIT_SUCCESS;
            }
            loki::qc::QcAnalyzer analyzer{cfg};
            loki::app::forEachSeries(data, "QC",
                [&](const loki::TimeSeries& ts, const std::string& dataset) {
                    analyzer.run(ts, dataset);
                });
            return EXIT_SUCCESS;
        });
}
