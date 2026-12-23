#include <commands.hpp>

#include <loki/app/appRunner.hpp>
#include <loki/spline/splineAnalyzer.hpp>
#include <loki/spline/splineConfigLoader.hpp>

#include <cstdlib>
#include <string>

namespace {

const loki::app::AppSpec SPEC{
    .name          = "loki_spline",
    .description   = "B-spline approximation for time series",
    .defaultConfig = "config/spline.json",
    .extraHelp     =
        "\nMethods (spline.method in config):\n"
        "  bspline  -- B-spline LSQ approximation (implemented).\n"
        "  nurbs    -- NURBS (placeholder, not yet implemented).\n"
        "\nFit modes (spline.bspline.fit_mode in config):\n"
        "  approximation       -- LSQ fit with nCtrl < nObs (default).\n"
        "  exact_interpolation -- Passes through all data points (nCtrl = nObs).\n"
        "                         Restricted to nObs <= exact_interpolation_max_n.\n"
};

} // namespace

int loki::cmd::spline(int argc, char* argv[])
{
    return loki::app::run(argc, argv, SPEC, loki::SplineConfigLoader::load,
        [](loki::SplineAppConfig& cfg) {
            const auto data = loki::app::loadTimeSeries(cfg);
            if (data.empty()) {
                LOKI_WARNING("No data loaded -- nothing to do.");
                return EXIT_SUCCESS;
            }
            loki::spline::SplineAnalyzer analyzer{cfg};
            loki::app::forEachSeries(data, "Spline analysis",
                [&](const loki::TimeSeries& ts, const std::string& dataset) {
                    analyzer.run(ts, dataset);
                });
            return EXIT_SUCCESS;
        });
}
