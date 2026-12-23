#include <commands.hpp>

#include <loki/app/appRunner.hpp>
#include <loki/clustering/clusteringAnalyzer.hpp>
#include <loki/clustering/clusteringConfigLoader.hpp>

#include <cstdlib>
#include <string>

namespace {

const loki::app::AppSpec SPEC{
    .name          = "loki_clustering",
    .description   = "k-means and DBSCAN clustering for time series",
    .defaultConfig = "config/clustering.json"
};

} // namespace

int loki::cmd::clustering(int argc, char* argv[])
{
    return loki::app::run(argc, argv, SPEC, loki::ClusteringConfigLoader::load,
        [](loki::ClusteringAppConfig& cfg) {
            const auto data = loki::app::loadTimeSeries(cfg);
            if (data.empty()) {
                LOKI_WARNING("No data loaded -- nothing to do.");
                return EXIT_SUCCESS;
            }
            loki::clustering::ClusteringAnalyzer analyzer{cfg};
            loki::app::forEachSeries(data, "Clustering",
                [&](const loki::TimeSeries& ts, const std::string& dataset) {
                    analyzer.run(ts, dataset);
                });
            return EXIT_SUCCESS;
        });
}
