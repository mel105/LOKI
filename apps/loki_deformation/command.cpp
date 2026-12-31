#include <commands.hpp>

#include <loki/app/appRunner.hpp>
#include <loki/geodesy/crustLoadAnalyzer.hpp>
#include <loki/geodesy/crustLoadLoader.hpp>
#include <loki/geodesy/deformationAnalyzer.hpp>
#include <loki/geodesy/deformationConfigLoader.hpp>
#include <loki/geodesy/deformationLoader.hpp>

#include <cstdlib>

namespace {

const loki::app::AppSpec SPEC{
    .name          = "loki_deformation",
    .description   = "Movements between two epochs with strain, movements by a load on the surface",
    .defaultConfig = "config/deformation.json",
    .extraHelp     =
        "\ndeformation.task \"epochs\" (default):\n"
        "Tests which points really moved and computes the strain tensor of the whole area and\n"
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
        "\ndeformation.task \"load\": how much the surface sinks and moves under water, snow or\n"
        "another load, elastic layered Earth (Farrell 1972)\n"
        "  load.file         areas:  name; X; Y; height [m]; density [kg/m^3], a vertex in a line\n"
        "  load.points_file  points: name; X; Y\n"
        "  load.crust_file   layers: thickness [km]; density [kg/m^3]; vp; vs [km/s]\n"
        "  load.coordinates  plane, or geodetic = latitude; longitude\n"
};

} // namespace

int loki::cmd::deformation(int argc, char* argv[])
{
    return loki::app::run(argc, argv, SPEC, loki::DeformationConfigLoader::load,
        [](loki::DeformationAppConfig& cfg) {
            if (cfg.deformation.task == "load") {
                loki::geodesy::CrustLoadAnalyzer(cfg).run(loki::geodesy::loadCrustLoads(cfg));
            } else {
                loki::geodesy::DeformationAnalyzer(cfg).run(loki::geodesy::loadEpochs(cfg));
            }
            return EXIT_SUCCESS;
        });
}
