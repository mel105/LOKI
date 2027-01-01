#include <commands.hpp>

#include <loki/app/appRunner.hpp>
#include <loki/geodesy/skyAnalyzer.hpp>
#include <loki/geodesy/skyConfigLoader.hpp>

#include <cstdlib>

namespace {

const loki::app::AppSpec SPEC{
    .name          = "loki_sky",
    .description   = "Time scales, position of the Sun, sunrise, sunset and length of days",
    .defaultConfig = "config/sky.json",
    .extraHelp     =
        "\nsky.task:\n"
        "    daylight -- sunrise, sunset, dawn, noon and length of days at sky.site, from\n"
        "                sky.daylight.start to sky.daylight.end\n"
        "    sun      -- azimuth and elevation of the Sun, at sky.site from sky.sun.start to\n"
        "                sky.sun.end, or for the lines of sky.sun.file:\n"
        "                name; latitude; longitude [deg]; height [m]; local date and time\n"
        "    time     -- conversion between UTC, UT1, TAI, TT, GPS, local and sidereal time,\n"
        "                times are in sky.time.file, one in a line\n"
        "    azimuth  -- azimuth of a target from theodolite readings to the Sun, sky.sights.file:\n"
        "                local time; face (1, 2); edge (left, right, centre); Sun; target\n"
        "    position -- latitude and longitude from elevations of the Sun, sky.sights.file:\n"
        "                local time; face (1, 2); edge (lower, upper, centre); vertical reading\n"
        "\nsky.time_zone: UTC; WET, CET, EET with European summer time; or a difference, +05:30\n"
        "sky.ut1:       table = UT1 from a table of the IERS, value = UTC + sky.dut1_s\n"
};

} // namespace

int loki::cmd::sky(int argc, char* argv[])
{
    return loki::app::run(argc, argv, SPEC, loki::SkyConfigLoader::load,
        [](loki::SkyAppConfig& cfg) {
            loki::geodesy::SkyAnalyzer(cfg).run();
            return EXIT_SUCCESS;
        });
}
