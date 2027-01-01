#include <commands.hpp>

#include <loki/app/appRunner.hpp>
#include <loki/geodesy/horizontalAnalyzer.hpp>
#include <loki/geodesy/networkAnalyzer.hpp>
#include <loki/geodesy/networkConfigLoader.hpp>
#include <loki/geodesy/networkLoader.hpp>
#include <loki/geodesy/spatialAnalyzer.hpp>

#include <cstdlib>

namespace {

const loki::app::AppSpec SPEC{
    .name          = "loki_network",
    .description   = "Adjustment of a levelling, horizontal or 3D network",
    .defaultConfig = "config/network.json",
    .extraHelp     =
        "\nLeast squares with the accuracy of the results and a test of every measurement.\n"
        "network.outliers \"remove\" leaves out measurements with a gross error.\n"
        "network.task \"plan\" gives the expected accuracy before measuring (horizontal, spatial):\n"
        "the measured values can be empty, every point needs approximate coordinates.\n"
        "\nnetwork.type \"levelling\": heights from height differences\n"
        "  network.points        name; height [m]; sigma [mm]; X; Y [m]\n"
        "                        Only the name is needed. A height without a sigma is fixed.\n"
        "                        X, Y are only for the map.\n"
        "  network.observations  from; to; height difference [m]; fourth column\n"
        "  Fourth column (network.weights):\n"
        "    length -- length of the line in km, network.unit_sigma_mm is the accuracy of 1 km\n"
        "    setups -- number of setups, network.unit_sigma_mm is the accuracy of one setup\n"
        "    sigma  -- standard deviation of the measurement in mm\n"
        "\nnetwork.type \"horizontal\": coordinates in a plane\n"
        "  network.points        name; fixed | weighted | new; X; Y [m]; sigma X; sigma Y [mm]\n"
        "  network.observations  distance;  from; to; value [m]; sigma [mm]\n"
        "                        direction; station; target; value; sigma; set\n"
        "                        angle;     station; left; right; value; sigma\n"
        "                        bearing;   from; to; value; sigma\n"
        "                        vector;    from; to; dX; dY [m]; sigma X; sigma Y [mm]; corr.\n"
        "  Angles in gon (sigma in mgon) or degrees (sigma in arcsec). network.horizontal.datum\n"
        "  \"free\" adjusts a free network.\n"
        "\nnetwork.type \"spatial\": coordinates in space, nothing is reduced to a map\n"
        "  network.points        name; fixed | weighted | new; three coordinates; sigma E; N; U [mm];\n"
        "                        deflection xi; eta [arcsec]; geoid height [m]\n"
        "  network.observations  distance;  from; to; slope value [m]; sigma [mm]; instrument; target [m]\n"
        "                        zenith;    from; to; value; sigma; instrument; target height [m]\n"
        "                        direction; station; target; value; sigma; set\n"
        "                        angle;     station; left; right; value; sigma\n"
        "                        azimuth;   from; to; value; sigma\n"
        "                        height;    from; to; levelled difference [m]; sigma [mm]\n"
        "                        vector;    from; to; dX; dY; dZ [m]; three sigmas [mm]; corr. 12; 13; 23\n"
        "  network.spatial.coordinates: local (E, N, height), ecef, geod, utm, jtsk.\n"
};

} // namespace

int loki::cmd::network(int argc, char* argv[])
{
    return loki::app::run(argc, argv, SPEC, loki::NetworkConfigLoader::load,
        [](loki::NetworkAppConfig& cfg) {
            if (cfg.network.type == "horizontal") {
                loki::geodesy::HorizontalAnalyzer(cfg).run(
                    loki::geodesy::loadHorizontalNetwork(cfg));
            } else if (cfg.network.type == "spatial") {
                loki::geodesy::SpatialAnalyzer(cfg).run(loki::geodesy::loadSpatialNetwork(cfg));
            } else {
                loki::geodesy::NetworkAnalyzer(cfg).run(loki::geodesy::loadNetwork(cfg));
            }
            return EXIT_SUCCESS;
        });
}
