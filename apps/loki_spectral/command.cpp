#include <commands.hpp>

#include <loki/app/appRunner.hpp>
#include <loki/spectral/spectralAnalyzer.hpp>
#include <loki/spectral/spectralConfigLoader.hpp>

#include <cstdlib>
#include <string>

namespace {

const loki::app::AppSpec SPEC{
    .name          = "loki_spectral",
    .description   = "Spectral analysis of time series (FFT / Lomb-Scargle)",
    .defaultConfig = "config/spectral.json"
};

} // namespace

int loki::cmd::spectral(int argc, char* argv[])
{
    return loki::app::run(argc, argv, SPEC, loki::SpectralConfigLoader::load,
        [](loki::SpectralAppConfig& cfg) {
            const auto data = loki::app::loadTimeSeries(cfg);
            if (data.empty()) {
                LOKI_WARNING("No data loaded -- nothing to do.");
                return EXIT_SUCCESS;
            }
            loki::spectral::SpectralAnalyzer analyzer{cfg};
            loki::app::forEachSeries(data, "Spectral analysis",
                [&](const loki::TimeSeries& ts, const std::string& dataset) {
                    analyzer.run(ts, dataset);
                });
            return EXIT_SUCCESS;
        });
}
