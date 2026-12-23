#include <commands.hpp>

#include <loki/app/appRunner.hpp>
#include <loki/kalman/kalmanAnalyzer.hpp>
#include <loki/kalman/kalmanConfigLoader.hpp>

#include <cstdlib>
#include <string>

namespace {

const loki::app::AppSpec SPEC{
    .name          = "loki_kalman",
    .description   = "Kalman filter, RTS smoother, and EM noise estimation",
    .defaultConfig = "config/kalman.json"
};

} // namespace

int loki::cmd::kalman(int argc, char* argv[])
{
    return loki::app::run(argc, argv, SPEC, loki::KalmanConfigLoader::load,
        [](loki::KalmanAppConfig& cfg) {
            const auto data = loki::app::loadTimeSeries(cfg);
            if (data.empty()) {
                LOKI_WARNING("No data loaded -- nothing to do.");
                return EXIT_SUCCESS;
            }
            loki::kalman::KalmanAnalyzer analyzer{cfg};
            loki::app::forEachSeries(data, "Kalman analysis",
                [&](const loki::TimeSeries& ts, const std::string& dataset) {
                    analyzer.run(ts, dataset);
                });
            return EXIT_SUCCESS;
        });
}
