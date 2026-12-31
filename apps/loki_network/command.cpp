#include <commands.hpp>

#include <loki/app/appRunner.hpp>
#include <loki/geodesy/networkAnalyzer.hpp>
#include <loki/geodesy/networkConfigLoader.hpp>
#include <loki/geodesy/networkLoader.hpp>

#include <cstdlib>

namespace {

const loki::app::AppSpec SPEC{
    .name          = "loki_network",
    .description   = "Adjustment of a levelling network",
    .defaultConfig = "config/network.json",
    .extraHelp     =
        "\nComputes heights from measured height differences by least squares, with the accuracy\n"
        "of the heights, the closures of loops and lines and a test of every measurement.\n"
        "\nFiles:\n"
        "  network.points        name; height [m]; sigma [mm]; X; Y [m]\n"
        "                        Only the name is needed. A height without a sigma is fixed.\n"
        "                        X, Y are only for the map.\n"
        "  network.observations  from; to; height difference [m]; fourth column\n"
        "\nFourth column (network.weights):\n"
        "  length -- length of the line in km, network.unit_sigma_mm is the accuracy of 1 km\n"
        "  setups -- number of setups, network.unit_sigma_mm is the accuracy of one setup\n"
        "  sigma  -- standard deviation of the measurement in mm\n\n"
        "The network is adjusted by unknown heights and by conditions, the protocol compares\n"
        "both results. network.outliers \"remove\" leaves out measurements with a gross error.\n"
};

} // namespace

int loki::cmd::network(int argc, char* argv[])
{
    return loki::app::run(argc, argv, SPEC, loki::NetworkConfigLoader::load,
        [](loki::NetworkAppConfig& cfg) {
            loki::geodesy::NetworkAnalyzer(cfg).run(loki::geodesy::loadNetwork(cfg));
            return EXIT_SUCCESS;
        });
}
