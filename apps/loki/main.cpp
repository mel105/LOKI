#include <loki/app/appRunner.hpp>
#include <loki/core/configLoader.hpp>
#include <loki/io/plot.hpp>

#include <cstdlib>
#include <string>

namespace {

const loki::app::AppSpec SPEC{
    .name          = "loki",
    .displayName   = "LOKI",
    .description   = "Statistical Analysis Toolkit",
    .defaultConfig = "config/loki_homogeneity.json",
    .extraHelp     =
        "\nArguments:\n"
        "  <config.json>   Path to the JSON configuration file.\n"
        "                  Defaults to config/loki_homogeneity.json\n"
        "                  if not supplied.\n"
        "\nConfiguration keys (JSON):\n"
        "  workspace               Absolute path to workspace root.\n"
        "  input.file              Input data file (relative to INPUT/).\n"
        "  input.time_format       gpst_seconds | mjd | utc | unix | index\n"
        "  input.delimiter         Column separator character.\n"
        "  input.comment_char      Comment line prefix character.\n"
        "  input.columns           Value column indices (empty = all).\n"
        "  input.merge_strategy    separate | merge\n"
        "  output.log_level        debug | info | warning | error\n"
        "  stats.enabled           true | false\n"
        "  stats.nan_policy        skip | throw | propagate\n"
        "  stats.hurst             true | false\n"
        "  plots.output_format     png | eps | svg\n"
        "  plots.enabled.*         time_series | histogram | acf | qq_plot | boxplot\n"
        "  homogeneity.method      snht | pettitt | buishand\n"
        "  homogeneity.significance_level   e.g. 0.05\n"
        "\nExamples:\n"
        "  loki.exe config/loki_homogeneity.json\n"
        "  loki.exe --help\n"
        "  loki.exe --version\n"
};

} // namespace

int main(int argc, char* argv[])
{
    return loki::app::run(argc, argv, SPEC, loki::ConfigLoader::load,
        [](loki::AppConfig& cfg) {
            const auto data = loki::app::loadTimeSeries(cfg);
            loki::app::logDescriptiveStats(cfg, data);

            loki::Plot plot(cfg);
            for (const auto& r : data) {
                for (const auto& ts : r.series) {
                    const std::string name = ts.metadata().stationId + "_"
                                           + ts.metadata().componentName;
                    if (cfg.plots.timeSeries) {
                        LOKI_INFO("Plotting timeSeries: " + name);
                        plot.timeSeries(ts);
                    }
                    if (cfg.plots.histogram) {
                        LOKI_INFO("Plotting histogram: " + name);
                        plot.histogram(ts);
                    }
                    if (cfg.plots.qqPlot) {
                        LOKI_INFO("Plotting qqPlot: " + name);
                        plot.qqPlot(ts);
                    }
                    if (cfg.plots.boxplot) {
                        LOKI_INFO("Plotting boxplot: " + name);
                        plot.boxplot(ts);
                    }
                }
            }
            LOKI_INFO("Plotting complete.");
            return EXIT_SUCCESS;
        });
}
