#include <loki/gnss/gpt3.hpp>

#include <loki/core/exceptions.hpp>
#include <loki/geodesy/geodeticGrid.hpp>

#include <algorithm>
#include <cmath>
#include <fstream>
#include <numbers>
#include <sstream>
#include <string>

using namespace loki;

namespace loki::gnss {

namespace {

constexpr int    ROWS = 36, COLUMNS = 72;
constexpr double STEP_DEG = 5.0, FIRST_LAT = 87.5, FIRST_LON = 2.5;
// Columns of the file: lat, lon, 4 x 5 values, undulation, height, a_h, a_w, lambda, Tm, gradients.
constexpr std::size_t PRESSURE = 2, TEMPERATURE = 7, HUMIDITY = 12, LAPSE = 17, UNDULATION = 22, HEIGHT = 23,
                      DECREASE = 34, MEAN_TEMP = 39, FILE_COLUMNS = 64;

} // namespace

Gpt3::Gpt3(const std::filesystem::path& file)
{
    std::ifstream in(file);
    if (!in.is_open()) throw IoException("Cannot open " + file.string());
    m_nodes.reserve(static_cast<std::size_t>(ROWS) * COLUMNS);
    std::string line;
    while (std::getline(in, line)) {
        if (line.empty() || line.front() == '%') continue;
        std::istringstream  values(line);
        std::vector<double> v;
        for (double x = 0.0; values >> x;) v.push_back(x);
        const auto   n   = static_cast<int>(m_nodes.size());
        const double lat = FIRST_LAT - STEP_DEG * (n / COLUMNS), lon = FIRST_LON + STEP_DEG * (n % COLUMNS);
        constexpr double SAME_DEG = 1.0e-3;
        if (v.size() != FILE_COLUMNS || std::abs(v[0] - lat) > SAME_DEG || std::abs(std::remainder(v[1] - lon, 360.0)) > SAME_DEG)
            throw ParseException("Not the GPT3 grid of 5 degrees, row " + std::to_string(n + 1) + ": " + file.string());
        const auto season = [&v](std::size_t first) {
            return Season{v[first], v[first + 1], v[first + 2], v[first + 3], v[first + 4]};
        };
        m_nodes.push_back({season(PRESSURE), season(TEMPERATURE), season(HUMIDITY), season(LAPSE), season(DECREASE),
                           season(MEAN_TEMP), v[UNDULATION], v[HEIGHT]});
    }
    if (m_nodes.size() != static_cast<std::size_t>(ROWS) * COLUMNS)
        throw ParseException("The GPT3 grid is not complete: " + file.string());
}

Gpt3 Gpt3::fromGrids()
{
    return Gpt3(loki::geodesy::findGrid("gpt3_5.grd"));
}

Gpt3Values Gpt3::at(double latRad, double lonRad, double hM, double doy) const
{
    constexpr double DEG = 180.0 / std::numbers::pi, YEAR_D = 365.25;
    const double     year = 2.0 * std::numbers::pi * doy / YEAR_D;
    const auto       value = [year](const Season& s) {
        return s[0] + s[1] * std::cos(year) + s[2] * std::sin(year) + s[3] * std::cos(2.0 * year)
             + s[4] * std::sin(2.0 * year);
    };
    const auto atNode = [&](const Node& n) {
        // The same constants as in the original programs of TU Wien.
        constexpr double GRAVITY = 9.80665, MOLAR_MASS = 28.965e-3, GAS_CONSTANT = 8.3143;
        const double     above = hM - n.undulationM - n.heightM;
        const double     t0    = value(n.temperatureK), q = value(n.humidityGkg) / 1000.0;
        const double     p0    = value(n.pressurePa) / 100.0;
        const double     virtualTemp = t0 * (1.0 + 0.6077 * q);
        const double     decrease    = std::exp(-GRAVITY * MOLAR_MASS / (GAS_CONSTANT * virtualTemp) * above);
        Gpt3Values       out;
        out.pressureHpa  = p0 * decrease;
        out.temperatureK = t0 + value(n.lapseKkm) / 1000.0 * above;
        out.vapourHpa    = q * p0 / (0.622 + 0.378 * q) * std::pow(decrease, value(n.vapourDecrease) + 1.0);
        out.meanTempK    = value(n.meanTempK);
        out.undulationM  = n.undulationM;
        return out;
    };

    // Bilinear from the four nodes around; over the last row near a pole only along the longitude.
    const double row = std::clamp((FIRST_LAT - latRad * DEG) / STEP_DEG, 0.0, ROWS - 1.0);
    double       column = (lonRad * DEG - FIRST_LON) / STEP_DEG;
    column -= COLUMNS * std::floor(column / COLUMNS);
    const int    r0 = std::min(static_cast<int>(row), ROWS - 2), c0 = static_cast<int>(column) % COLUMNS;
    const double south = row - r0, east = column - std::floor(column);
    Gpt3Values   out;
    for (int i = 0; i < 2; ++i) {
        for (int j = 0; j < 2; ++j) {
            const double     w = (i == 1 ? south : 1.0 - south) * (j == 1 ? east : 1.0 - east);
            const Gpt3Values n = atNode(m_nodes[static_cast<std::size_t>((r0 + i) * COLUMNS + (c0 + j) % COLUMNS)]);
            out.pressureHpa += w * n.pressureHpa;
            out.temperatureK += w * n.temperatureK;
            out.vapourHpa += w * n.vapourHpa;
            out.meanTempK += w * n.meanTempK;
            out.undulationM += w * n.undulationM;
        }
    }
    return out;
}

} // namespace loki::gnss
