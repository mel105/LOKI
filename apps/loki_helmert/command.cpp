#include <commands.hpp>

#include <loki/app/appRunner.hpp>
#include <loki/geodesy/helmertAnalyzer.hpp>
#include <loki/geodesy/helmertConfigLoader.hpp>
#include <loki/io/geodesyLoader.hpp>

#include <cstdlib>

namespace {

const loki::app::AppSpec SPEC{
    .name          = "loki_helmert",
    .description   = "Helmert transformation estimated from identical points",
    .defaultConfig = "config/helmert.json",
    .extraHelp     =
        "\nEstimates the shift, rotation and scale between two systems from points with\n"
        "coordinates in both, and transforms the other points of the source file.\n"
        "\nFiles (helmert.source, helmert.target): one point in a line\n"
        "  name; X; Y; Z [m]               coord_system \"ecef\", any Cartesian system\n"
        "  name; lat; lon [deg]; h [m]     coord_system \"geod\"\n"
        "  then optionally the accuracy, 6 columns. Points are paired by their names.\n"
        "\nModels (helmert.model):\n"
        "  similarity_3d -- shifts, rotations and scale; parts of it can be switched off in\n"
        "                   helmert.estimate (tx, ty, tz, rx, ry, rz, scale).\n"
        "  congruent_2d  -- plane, two shifts and a rotation.\n"
        "  similarity_2d -- plane, two shifts, a rotation and a scale.\n"
        "  affine_2d     -- plane, six parameters: each axis has its own scale and direction.\n"
        "  Files of the 2D models: name; X; Y [m], optionally 3 columns of accuracy.\n\n"
        "Every point is tested for a gross error; helmert.outliers \"remove\" leaves the\n"
        "bad ones out.\n"
};

} // namespace

int loki::cmd::helmert(int argc, char* argv[])
{
    return loki::app::run(argc, argv, SPEC, loki::HelmertConfigLoader::load,
        [](loki::HelmertAppConfig& cfg) {
            const auto source = loki::io::GeodesyLoader(cfg, cfg.helmert.source.input).load();
            const auto target = loki::io::GeodesyLoader(cfg, cfg.helmert.target.input).load();
            loki::geodesy::HelmertAnalyzer(cfg).run(source, target);
            return EXIT_SUCCESS;
        });
}
