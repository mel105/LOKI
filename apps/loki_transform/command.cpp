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
        "  utm    -- UTM: easting, northing, h [m]; zone in transform.utm.\n"
        "  laea   -- Lambert azimuthal equal-area: easting, northing, h [m]; transform.laea,\n"
        "            default ETRS89-LAEA Europe (EPSG:3035).\n"
        "  lcc    -- Lambert conformal conic: easting, northing, h [m]; transform.lcc,\n"
        "            default ETRS89-LCC Europe (EPSG:3034).\n"
        "  jtsk   -- S-JTSK: Y, X, height [m]; Slovakia, JTSK03 or Czechia in transform.jtsk.\n"
        "\nHeights (transform.height): ellipsoidal, Bpv in Slovakia or Czechia, EVRF2007 in\n"
        "Slovakia, for geod and all maps.\n"
        "\nReference frames (transform.frame): ITRF2020, 2014, 2008, 2005, 2000 and ETRF2020,\n"
        "2014, 2000 at a given epoch; with velocities also to another epoch.\n"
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
            const loki::io::GeodesyLoadResult points = loader.load();
            loki::geodesy::resolveUtmZone(cfg.transform, points);
            loki::geodesy::TransformAnalyzer(cfg).run(points);
            return EXIT_SUCCESS;
        });
}
