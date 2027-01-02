#pragma once

#include <array>
#include <filesystem>
#include <vector>

namespace loki::gnss {

/**
 * @brief Mean state of the atmosphere at a place and a day of the year.
 */
struct Gpt3Values {
    double pressureHpa  {0.0};
    double temperatureK {0.0};
    double vapourHpa    {0.0};      ///< Pressure of water vapour.
    double meanTempK    {0.0};      ///< Mean temperature weighted by water vapour.
    double undulationM  {0.0};      ///< Height of the geoid over the ellipsoid, from the coarse grid [m].
};

/**
 * @brief Model GPT3 (Landskron and Boehm 2018), grid of 5 degrees.
 *
 * Gives the usual pressure and temperature of a place from ten years of a
 * weather model: a mean, a yearly and a half-yearly wave. It knows nothing
 * about the weather of a given day, pressure can differ by 20 hPa.
 *
 * The grid comes from the VMF Data Server of TU Wien, CC BY 4.0.
 */
class Gpt3 {
public:
    /**
     * @brief Reads the grid file gpt3_5.grd.
     * @throws IoException, ParseException
     */
    explicit Gpt3(const std::filesystem::path& file);

    /// @brief Reads the grid downloaded by CMake. @throws FileNotFoundException
    static Gpt3 fromGrids();

    /**
     * @brief Values at a place.
     * @param latRad  Geodetic latitude [rad].
     * @param lonRad  Longitude [rad].
     * @param hM      Height over the ellipsoid [m].
     * @param doy     Day of the year with its fraction, 1.0 = 1 January 0 h.
     */
    [[nodiscard]] Gpt3Values at(double latRad, double lonRad, double hM, double doy) const;

private:
    /// Mean, cosine and sine of the year, cosine and sine of half a year.
    using Season = std::array<double, 5>;
    struct Node {
        Season pressurePa{}, temperatureK{}, humidityGkg{}, lapseKkm{}, vapourDecrease{}, meanTempK{};
        double undulationM{0.0}, heightM{0.0};
    };
    std::vector<Node> m_nodes;      ///< By rows from the north, each from the longitude 2.5 deg.
};

} // namespace loki::gnss
