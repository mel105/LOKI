#include <commands.hpp>

#include <loki/app/appRunner.hpp>
#include <loki/io/loader.hpp>
#include <loki/multivariate/multivariateAnalyzer.hpp>
#include <loki/multivariate/multivariateAssembler.hpp>
#include <loki/multivariate/multivariateConfigLoader.hpp>
#include <loki/multivariate/multivariateCsvExport.hpp>
#include <loki/multivariate/multivariateProtocol.hpp>
#include <loki/multivariate/plotMultivariate.hpp>
#include <loki/stats/descriptive.hpp>

#include <cstdlib>
#include <string>

namespace {

const loki::app::AppSpec SPEC{
    .name          = "loki_multivariate",
    .description   = "Multivariate time series analysis pipeline",
    .defaultConfig = "config/multivariate.json",
    .extraHelp     =
        "\n"
        "Methods (configured per JSON):\n"
        "  ccf          Cross-correlation function matrix\n"
        "  pca          Principal Component Analysis\n"
        "  mssa         Multivariate Singular Spectrum Analysis\n"
        "  var          Vector Autoregression + Granger causality\n"
        "  factor       Factor Analysis (Varimax rotation)\n"
        "  cca          Canonical Correlation Analysis\n"
        "  lda          Linear / Quadratic Discriminant Analysis\n"
        "  mahalanobis  Multivariate outlier detection\n"
        "  manova       One-way MANOVA\n"
};

} // namespace

int loki::cmd::multivariate(int argc, char* argv[])
{
    return loki::app::run(argc, argv, SPEC, loki::MultivariateConfigLoader::load,
        [](loki::MultivariateAppConfig& cfg) {
            // -- Assemble multivariate series
            // MultivariateAssembler loads each file via Loader, synchronises timestamps,
            // gap-fills, and optionally standardises all channels into one matrix.
            loki::multivariate::MultivariateSeries mvSeries;
            try {
                loki::multivariate::MultivariateAssembler assembler(cfg);
                mvSeries = assembler.assemble();

                LOKI_INFO("Assembly complete: "
                          + std::to_string(mvSeries.nObs()) + " obs x "
                          + std::to_string(mvSeries.nChannels()) + " channels.");

                // Log channel names.
                for (int j = 0; j < static_cast<int>(mvSeries.nChannels()); ++j) {
                    LOKI_INFO("  Channel[" + std::to_string(j) + "] = "
                              + mvSeries.channelName(j));
                }
            } catch (const loki::LOKIException& ex) {
                LOKI_ERROR(std::string("Assembly failed: ") + ex.what());
                return EXIT_FAILURE;
            }

            // -- Descriptive statistics
            if (cfg.stats.enabled) {
                try {
                    for (int j = 0; j < static_cast<int>(mvSeries.nChannels()); ++j) {
                        const Eigen::VectorXd col = mvSeries.data().col(j);
                        std::vector<double> vals(static_cast<std::size_t>(col.size()));
                        for (Eigen::Index i = 0; i < col.size(); ++i) {
                            vals[static_cast<std::size_t>(i)] = col(i);
                        }
                        const auto st = loki::stats::summarize(
                            vals, cfg.stats.nanPolicy, cfg.stats.hurst);
                        LOKI_INFO(loki::stats::formatSummary(st, mvSeries.channelName(j)));
                    }
                } catch (const loki::LOKIException& ex) {
                    LOKI_ERROR(std::string("Descriptive statistics failed: ") + ex.what());
                }
            }

            // -- Build dataset stem for output naming
            // Use first file stem as dataset identifier.
            std::string stem = "multivariate";
            if (!cfg.multivariate.input.files.empty()) {
                stem = std::filesystem::path(
                    cfg.multivariate.input.files[0].path).stem().string();
            }

            // -- Run analysis
            loki::multivariate::MultivariateResult result;
            try {
                loki::multivariate::MultivariateAnalyzer analyzer(cfg);
                result = analyzer.run(mvSeries, stem);
            } catch (const loki::LOKIException& ex) {
                LOKI_ERROR(std::string("Analysis failed: ") + ex.what());
                return EXIT_FAILURE;
            }

            // -- CSV tables
            try {
                loki::multivariate::MultivariateCsvExport csvExport(cfg);
                csvExport.write(mvSeries, result, stem);
            } catch (const loki::LOKIException& ex) {
                LOKI_ERROR(std::string("CSV export failed: ") + ex.what());
            }

            // -- Plots
            try {
                loki::multivariate::PlotMultivariate plotter(cfg);
                plotter.plotAll(mvSeries, result, stem);
            } catch (const loki::LOKIException& ex) {
                LOKI_ERROR(std::string("Plotting failed: ") + ex.what());
                // Non-fatal -- continue to finish.
            }

            // -- Protocol
            try {
                loki::multivariate::MultivariateProtocol protocol(cfg);
                protocol.write(mvSeries, result, stem);
            } catch (const loki::LOKIException& ex) {
                LOKI_ERROR(std::string("Protocol writing failed: ") + ex.what());
            }
            return EXIT_SUCCESS;
        });
}
