#include <commands.hpp>

#include <loki/app/appRunner.hpp>
#include <loki/geodesy/transformAnalyzer.hpp>
#include <loki/geodesy/transformConfigLoader.hpp>
#include <loki/io/geodesyLoader.hpp>

#include <cstdlib>

namespace {

const loki::app::AppSpec SPEC{
    .name          = "loki_transform",
    .description   = "coordinate transformations with propagation of accuracy",
    .defaultConfig = "config/transform.json",
    .extraHelp     =
        "\nCoordinate systems (transform.input.coord_system, transform.output_system):\n"
        "  ecef   -- Earth-Centred Earth-Fixed: X, Y, Z [m].\n"
        "  geod   -- Geodetic: lat [deg], lon [deg], h [m].\n"
        "  sphere -- Spherical: lat [deg], lon [deg], radius [m].\n"
        "  enu    -- Local topocentric: E [m], N [m], U [m] from transform.enu_origin.\n"
        "\nAccuracy: columns after the coordinates hold the covariance matrix or the\n"
        "standard deviations with correlations. It is propagated to the output system\n"
        "and the first points are checked by a Monte Carlo simulation.\n"
};

} // namespace

int loki::cmd::transform(int argc, char* argv[])
{
    return loki::app::run(argc, argv, SPEC, loki::TransformConfigLoader::load,
        [](loki::TransformAppConfig& cfg) {
            const loki::io::GeodesyLoader loader(cfg, cfg.transform.input);
            loki::geodesy::TransformAnalyzer(cfg).run(loader.load());
            return EXIT_SUCCESS;
        });
}
