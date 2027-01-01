#include <commands.hpp>

#include <loki/app/appRunner.hpp>
#include <loki/geodesy/orbitAnalyzer.hpp>
#include <loki/geodesy/orbitConfigLoader.hpp>

#include <cstdlib>

namespace {

const loki::app::AppSpec SPEC{
    .name          = "loki_orbit",
    .description   = "Orbits of satellites, their tracks on the Earth and passes over a place",
    .defaultConfig = "config/orbit.json",
    .extraHelp     =
        "\norbit.task:\n"
        "    orbit    -- positions of one satellite in orbit.interval, its track on the Earth, and how\n"
        "                much the single forces move it from the ellipse of Kepler\n"
        "    passes   -- when and where the satellites are seen from orbit.site\n"
        "    elements -- Keplerian elements, position and velocity of all the orbits in the file\n"
        "    fit      -- orbit by least squares from positions: name; epoch; x; y; z [m] and standard\n"
        "                deviations [m], with the accuracy and a comparison of simpler models\n"
        "    lagrange -- slow changes of the mean elements by the equations of Lagrange, what each force\n"
        "                causes, and a comparison with the numerical orbit\n"
        "\norbit.source, content of orbit.file:\n"
        "    tle      -- two-line elements (celestrak.org), computed by SGP4\n"
        "    elements -- name; epoch; semi-major axis [km]; eccentricity; inclination; node;\n"
        "                argument of perigee; anomaly [deg]\n"
        "    state    -- name; epoch; x; y; z [m]; vx; vy; vz [m/s]\n"
        "The last two are integrated numerically with orbit.forces.\n"
};

} // namespace

int loki::cmd::orbit(int argc, char* argv[])
{
    return loki::app::run(argc, argv, SPEC, loki::OrbitConfigLoader::load,
        [](loki::OrbitAppConfig& cfg) {
            loki::geodesy::OrbitAnalyzer(cfg).run();
            return EXIT_SUCCESS;
        });
}
