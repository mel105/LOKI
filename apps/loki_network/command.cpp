#include <commands.hpp>

#include <loki/app/appRunner.hpp>
#include <loki/geodesy/horizontalAnalyzer.hpp>
#include <loki/geodesy/networkAnalyzer.hpp>
#include <loki/geodesy/networkConfigLoader.hpp>
#include <loki/geodesy/networkLoader.hpp>

#include <cstdlib>

namespace {

const loki::app::AppSpec SPEC{
    .name          = "loki_network",
    .description   = "Adjustment of a levelling or horizontal network",
    .defaultConfig = "config/network.json",
    .extraHelp     =
        "\nLeast squares with the accuracy of the results and a test of every measurement.\n"
        "network.outliers \"remove\" leaves out measurements with a gross error.\n"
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
};

} // namespace

int loki::cmd::network(int argc, char* argv[])
{
    return loki::app::run(argc, argv, SPEC, loki::NetworkConfigLoader::load,
        [](loki::NetworkAppConfig& cfg) {
            if (cfg.network.type == "horizontal") {
                loki::geodesy::HorizontalAnalyzer(cfg).run(
                    loki::geodesy::loadHorizontalNetwork(cfg));
            } else {
                loki::geodesy::NetworkAnalyzer(cfg).run(loki::geodesy::loadNetwork(cfg));
            }
            return EXIT_SUCCESS;
        });
}
