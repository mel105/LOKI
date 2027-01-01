#include <commands.hpp>

#include <loki/app/appRunner.hpp>
#include <loki/geodesy/crustLoadAnalyzer.hpp>
#include <loki/geodesy/crustLoadLoader.hpp>
#include <loki/geodesy/deformationAnalyzer.hpp>
#include <loki/geodesy/deformationConfigLoader.hpp>
#include <loki/geodesy/deformationLoader.hpp>
#include <loki/geodesy/miningAnalyzer.hpp>
#include <loki/geodesy/miningLoader.hpp>
#include <loki/geodesy/plateAnalyzer.hpp>
#include <loki/geodesy/plateLoader.hpp>
#include <loki/geodesy/tideAnalyzer.hpp>
#include <loki/geodesy/tideLoader.hpp>

#include <cstdlib>

namespace {

const loki::app::AppSpec SPEC{
    .name          = "loki_deformation",
    .description   = "Movements between two epochs, by a load, over a mine, of tectonic plates and by tides",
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
        "\ndeformation.task \"mining\": subsidence, tilt, horizontal movement and strain over mined\n"
        "panels and their development in time (Knothe, Budryk)\n"
        "  mining.file         panels: name; X; Y; thickness [m]; depth [m]; start; end; factor\n"
        "  mining.points_file  points: name; X; Y\n"
        "  mining.time_rate    Knothe's coefficient c [1/year], 0 = the surface sinks at once\n"
        "\ndeformation.task \"plate\": Euler poles of tectonic plates from velocities of stations,\n"
        "stations that move differently and velocities at places without a measurement\n"
        "  plate.file  stations: name; latitude; longitude [deg]; vE; vN; sigma E; sigma N [mm/yr];\n"
        "              correlation; plate. Without vE and vN the velocity is computed.\n"
        "\ndeformation.task \"tide\": movement of points up, to the north and to the east by the tides\n"
        "of the solid Earth (Moon and Sun, IERS Conventions 2010) and of the ocean\n"
        "  tide.file        points: name; latitude; longitude [deg]; height [m]\n"
        "  tide.ocean_file  ocean loading of the points in the format BLQ, may be empty\n"
        "  tide.start, tide.days, tide.step_minutes: times of the results\n"
};

} // namespace

int loki::cmd::deformation(int argc, char* argv[])
{
    return loki::app::run(argc, argv, SPEC, loki::DeformationConfigLoader::load,
        [](loki::DeformationAppConfig& cfg) {
            if (cfg.deformation.task == "load") {
                loki::geodesy::CrustLoadAnalyzer(cfg).run(loki::geodesy::loadCrustLoads(cfg));
            } else if (cfg.deformation.task == "mining") {
                loki::geodesy::MiningAnalyzer(cfg).run(loki::geodesy::loadMining(cfg));
            } else if (cfg.deformation.task == "plate") {
                loki::geodesy::PlateAnalyzer(cfg).run(loki::geodesy::loadPlates(cfg));
            } else if (cfg.deformation.task == "tide") {
                loki::geodesy::TideAnalyzer(cfg).run(loki::geodesy::loadTides(cfg));
            } else {
                loki::geodesy::DeformationAnalyzer(cfg).run(loki::geodesy::loadEpochs(cfg));
            }
            return EXIT_SUCCESS;
        });
}
