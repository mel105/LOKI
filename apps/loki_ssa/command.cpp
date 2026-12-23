#include <commands.hpp>

#include <loki/app/appRunner.hpp>
#include <loki/ssa/ssaConfigLoader.hpp>
#include <loki/ssa/ssaPipeline.hpp>

#include <cstdlib>
#include <string>

namespace {

const loki::app::AppSpec SPEC{
    .name          = "loki_ssa",
    .description   = "Singular Spectrum Analysis pipeline",
    .defaultConfig = "config/ssa.json",
};

} // namespace

int loki::cmd::ssa(int argc, char* argv[])
{
    return loki::app::run(argc, argv, SPEC, loki::SsaConfigLoader::load,
        [](loki::SsaAppConfig& cfg) {
            const auto data = loki::app::loadTimeSeries(cfg);
            loki::app::logDescriptiveStats(cfg, data);

            const loki::ssa::SsaPipeline pipeline{cfg};
            loki::app::forEachSeries(data, "SSA pipeline",
                [&](const loki::TimeSeries& ts, const std::string& /*dataset*/) {
                    pipeline.run(ts);
                });
            return EXIT_SUCCESS;
        });
}
