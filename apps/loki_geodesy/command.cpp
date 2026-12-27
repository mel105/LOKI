#include <commands.hpp>

#include <loki/app/appRunner.hpp>
#include <loki/geodesy/geodesyAnalyzer.hpp>
#include <loki/geodesy/geodesyConfig.hpp>
#include <loki/geodesy/geodesyConfigLoader.hpp>
#include <loki/geodesy/geodesyResult.hpp>
#include <loki/geodesy/plotGeodesy.hpp>
#include <loki/io/geodesyLoader.hpp>

#include <cstdlib>
#include <string>

namespace {

const loki::app::AppSpec SPEC{
    .name          = "loki_geodesy",
    .description   = "geodetic problems: distances, end points, lines, areas",
    .defaultConfig = "config/geodesy.json",
    .extraHelp     =
        "\nTasks (geodesy.task), with the accuracy if the file has it:\n"
        "  inverse -- distance and azimuths between consecutive points of the file.\n"
        "  direct  -- end point from the start point, azimuth [deg] and distance [m].\n"
        "  line    -- geodesic and loxodrome between consecutive points, without accuracy.\n"
        "  polygon -- area and perimeter, compared with the area on a map.\n"
        "Conversion between coordinate systems, with accuracy: program loki_transform.\n"
        "\nCoordinate systems (geodesy.input.coord_system):\n"
        "  ecef   -- Earth-Centred Earth-Fixed: X, Y, Z [m].\n"
        "  geod   -- Geodetic: lat [deg], lon [deg], h [m].\n"
        "  sphere -- Spherical: lat [deg], lon [deg], radius [m].\n"
        "  enu    -- Local topocentric: E [m], N [m], U [m].\n"
        "\nEllipsoid models:\n"
        "  WGS84, GRS80, Bessel, Krasovsky, Clarke1866\n"
};

} // namespace

int loki::cmd::geodesy(int argc, char* argv[])
{
    return loki::app::run(argc, argv, SPEC, loki::GeodesyConfigLoader::load,
        [](loki::GeodesyAppConfig& cfg) {
            loki::io::GeodesyLoadResult loadResult;
            try {
                loki::io::GeodesyLoader loader(cfg, cfg.geodesy.input);
                loadResult = loader.load();
            } catch (const loki::LOKIException& ex) {
                LOKI_ERROR(std::string("Data loading failed: ") + ex.what());
                return EXIT_FAILURE;
            }

            if (loadResult.positions.empty()) {
                LOKI_WARNING("No points found -- nothing to do.");
                return EXIT_SUCCESS;
            }

            const std::string datasetName = loki::app::datasetName(loadResult.filePath);

            LOKI_INFO("Loaded " + std::to_string(loadResult.positions.size())
                      + " points from '" + loadResult.filePath.string() + "'");

            loki::geodesy::GeodesyAnalyzer analyzer(cfg);

            loki::geodesy::GeodesyResult result;
            try {
                result = analyzer.run(loadResult);
            } catch (const loki::LOKIException& ex) {
                LOKI_ERROR(std::string("Geodesy analysis failed: ") + ex.what());
                return EXIT_FAILURE;
            }

            loki::geodesy::PlotGeodesy plotter(cfg, datasetName);

            if (cfg.geodesyPlots.geodDistanceBar && !result.lines.empty())
                plotter.plotDistances(result.lines);
            return EXIT_SUCCESS;
        });
}
