#include <commands.hpp>

#include <loki/app/appRunner.hpp>
#include <loki/geodesy/deformationAnalyzer.hpp>
#include <loki/geodesy/deformationConfigLoader.hpp>
#include <loki/geodesy/deformationLoader.hpp>

#include <cstdlib>

namespace {

const loki::app::AppSpec SPEC{
    .name          = "loki_deformation",
    .description   = "Movements of points between two epochs and strain of the area",
    .defaultConfig = "config/deformation.json",
    .extraHelp     =
        "\nTests which points really moved and computes the strain tensor of the whole area and\n"
        "of triangles, everything with accuracy.\n"
        "\ndeformation.epoch1, deformation.epoch2: coordinates of the points in a plane\n"
        "    name; X; Y [m]; sigma X; sigma Y [mm]; correlation\n"
        "  or a result of loki_network, network_*_positions.csv.\n"
        "\ndeformation.datum, difference of the systems of both epochs:\n"
        "    given      -- none, both epochs have the same known points\n"
        "    shift      -- two shifts\n"
        "    rigid      -- shifts and rotation, two free networks\n"
        "    similarity -- shifts, rotation and scale, free networks without distances\n"
        "  Except for given, the program finds the stable points and fits the systems to them.\n"
        "  deformation.reference_points limits the search to the listed points.\n"
};

} // namespace

int loki::cmd::deformation(int argc, char* argv[])
{
    return loki::app::run(argc, argv, SPEC, loki::DeformationConfigLoader::load,
        [](loki::DeformationAppConfig& cfg) {
            loki::geodesy::DeformationAnalyzer(cfg).run(loki::geodesy::loadEpochs(cfg));
            return EXIT_SUCCESS;
        });
}
