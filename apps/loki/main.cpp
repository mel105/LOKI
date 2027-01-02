#include <commands.hpp>

#include <loki/app/appRunner.hpp>
#include <loki/core/configLoader.hpp>
#include <loki/io/plot.hpp>

#include <array>
#include <cstdlib>
#include <filesystem>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <string>
#include <string_view>

namespace {

/// One "loki <name> ..." command: the program it stands for and its entry point.
struct Command {
    std::string_view name;
    std::string_view program;
    std::string_view summary;
    int (*run)(int, char*[]);
};

const std::array COMMANDS{
    Command{"arima", "loki_arima", "ARIMA/SARIMA modelling", &loki::cmd::arima},
    Command{"clustering", "loki_clustering", "k-means and DBSCAN clustering", &loki::cmd::clustering},
    Command{"decomposition", "loki_decomposition", "classical and STL decomposition", &loki::cmd::decomposition},
    Command{"deformation", "loki_deformation", "movements of points between two epochs and strain", &loki::cmd::deformation},
    Command{"evt", "loki_evt", "extreme value theory (GPD/GEV, return levels)", &loki::cmd::evt},
    Command{"filter", "loki_filter", "signal filtering", &loki::cmd::filter},
    Command{"geodesy", "loki_geodesy", "geodesic distances and azimuths", &loki::cmd::geodesy},
    Command{"gnss", "loki_gnss", "GNSS processing (SPP, PPP, product download)", &loki::cmd::gnss},
    Command{"gnss_qc", "loki_gnss_qc", "quality control of GNSS observations", &loki::cmd::gnssQc},
    Command{"helmert", "loki_helmert", "Helmert transformation from identical points", &loki::cmd::helmert},
    Command{"homogeneity", "homogenization", "homogeneity analysis (change points)", &loki::cmd::homogeneity},
    Command{"iono", "loki_iono", "electrons in the ionosphere (TEC) over a GNSS station", &loki::cmd::iono},
    Command{"kalman", "loki_kalman", "Kalman filter and RTS smoother", &loki::cmd::kalman},
    Command{"kriging", "loki_kriging", "kriging interpolation for time series", &loki::cmd::kriging},
    Command{"multivariate", "loki_multivariate", "multivariate analysis (PCA, VAR, ...)", &loki::cmd::multivariate},
    Command{"network", "loki_network", "adjustment of a levelling or horizontal network", &loki::cmd::network},
    Command{"orbit", "loki_orbit", "orbits of satellites and their passes over a place", &loki::cmd::orbit},
    Command{"outlier", "loki_outlier", "outlier detection and removal", &loki::cmd::outlier},
    Command{"qc", "loki_qc", "quality control report", &loki::cmd::qc},
    Command{"regression", "loki_regression", "regression analysis", &loki::cmd::regression},
    Command{"simulate", "loki_simulate", "synthetic series and parametric bootstrap", &loki::cmd::simulate},
    Command{"sky", "loki_sky", "time scales, position of the Sun, sunrise and sunset", &loki::cmd::sky},
    Command{"spatial", "loki_spatial", "2-D spatial interpolation", &loki::cmd::spatial},
    Command{"spectral", "loki_spectral", "spectral analysis (FFT, Lomb-Scargle)", &loki::cmd::spectral},
    Command{"spline", "loki_spline", "B-spline approximation", &loki::cmd::spline},
    Command{"ssa", "loki_ssa", "singular spectrum analysis", &loki::cmd::ssa},
    Command{"stationarity", "loki_stationarity", "stationarity tests (ADF, KPSS, PP)", &loki::cmd::stationarity},
    Command{"transform", "loki_transform", "coordinate transformations with accuracy", &loki::cmd::transform},
    Command{"tropo", "loki_tropo", "delay in the troposphere and water vapour from GNSS", &loki::cmd::tropo}
};

const Command* findCommand(std::string_view name)
{
    for (const Command& c : COMMANDS) {
        if (c.name == name) return &c;
    }
    return nullptr;
}

std::string commandList()
{
    std::ostringstream os;
    os << "\nCommands (loki <command> <config.json> [options]):\n";
    for (const Command& c : COMMANDS) {
        os << "  " << std::left << std::setw(15) << c.name << c.summary
           << "  [same as " << c.program << "]\n";
    }
    os << "  Help of one command: loki <command> --help\n";
    return os.str();
}

/// Help and spec of the basic run "loki <config.json>" (plots of the input series).
loki::app::AppSpec baseSpec()
{
    return loki::app::AppSpec{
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
            "  loki.exe outlier config/outlier.json\n"
            "  loki.exe --help\n"
            "  loki.exe --version\n"
    };
}

/// True when arg looks like a command name: not an option, not a JSON file, not an existing path.
bool looksLikeCommand(std::string_view arg)
{
    if (arg.empty() || arg.front() == '-') return false;
    if (arg.ends_with(".json")) return false;
    std::error_code ec;
    return !std::filesystem::exists(std::filesystem::path(arg), ec);
}

} // namespace

int main(int argc, char* argv[])
{
    if (argc >= 2) {
        const std::string_view first(argv[1]);
        if (const Command* c = findCommand(first)) {
            // The command sees its own name as argv[0] and the rest as its arguments.
            return c->run(argc - 1, argv + 1);
        }
        if (looksLikeCommand(first)) {
            std::cerr << "[loki] Unknown command: " << first << "\n" << commandList();
            return EXIT_FAILURE;
        }
    }

    loki::app::AppSpec spec = baseSpec();
    spec.extraHelp = commandList() + spec.extraHelp;
    return loki::app::run(argc, argv, spec, loki::ConfigLoader::load,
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
