#include <commands.hpp>

#include <loki/app/appRunner.hpp>
#include <loki/io/spatialLoader.hpp>
#include <loki/spatial/plotSpatial.hpp>
#include <loki/spatial/spatialAnalyzer.hpp>
#include <loki/spatial/spatialConfig.hpp>
#include <loki/spatial/spatialConfigLoader.hpp>

#include <cstdlib>
#include <string>

namespace {

const loki::app::AppSpec SPEC{
    .name          = "loki_spatial",
    .description   = "2-D spatial interpolation",
    .defaultConfig = "config/spatial.json",
    .extraHelp     =
        "\nMethods (spatial.method in config):\n"
        "  kriging          -- Spatial Kriging (simple/ordinary/universal).\n"
        "  idw              -- Inverse Distance Weighting.\n"
        "  rbf              -- Radial Basis Function interpolation.\n"
        "  natural_neighbor -- Sibson Natural Neighbor interpolation.\n"
        "  bspline_surface  -- Tensor product B-spline surface.\n"
        "  nurbs            -- PLACEHOLDER (not implemented in v1).\n"
        "\nInput file format:\n"
        "  One observation per line: x y v1 [v2 ...]\n"
        "  Comment lines start with comment_prefix (#, %, !, //, ;, *).\n"
        "  Column names extracted from comment lines: # NAME unit desc\n"
        "  No-data values filtered per column (no_data_value in config).\n"
};

} // namespace

int loki::cmd::spatial(int argc, char* argv[])
{
    return loki::app::run(argc, argv, SPEC, loki::SpatialConfigLoader::load,
        [](loki::SpatialAppConfig& cfg) {
            // Load spatial scatter data.
            loki::io::SpatialLoadResult loadResult;
            try {
                loki::io::SpatialLoader loader(cfg, cfg.spatial.input);
                loadResult = loader.load();
            } catch (const loki::LOKIException& ex) {
                LOKI_ERROR(std::string("Data loading failed: ") + ex.what());
                return EXIT_FAILURE;
            }

            if (loadResult.variables.empty()) {
                LOKI_WARNING("No variable columns found -- nothing to do.");
                return EXIT_SUCCESS;
            }

            const std::string datasetName = loki::app::datasetName(loadResult.filePath);

            loki::spatial::SpatialAnalyzer analyzer(cfg);
            loki::spatial::PlotSpatial     plotter(cfg);

            for (std::size_t v = 0; v < loadResult.variables.size(); ++v) {
                const auto& pts     = loadResult.variables[v];
                const auto& varName = loadResult.varNames[v];

                if (pts.size() < 3) {
                    LOKI_WARNING("Variable '" + varName + "' has fewer than 3 valid points ("
                                 + std::to_string(pts.size()) + ") -- skipped.");
                    continue;
                }

                LOKI_INFO("Processing variable '" + varName
                          + "'  n=" + std::to_string(pts.size()));
                try {
                    const auto result = analyzer.run(pts, datasetName, varName);
                    plotter.plot(result, datasetName);
                } catch (const loki::LOKIException& ex) {
                    LOKI_ERROR("Spatial analysis failed for '" + varName + "': " + ex.what());
                }
            }
            return EXIT_SUCCESS;
        });
}
