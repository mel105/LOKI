#include <loki/geodesy/plateLoader.hpp>

#include "textTable.hpp"

#include <loki/core/exceptions.hpp>
#include <loki/core/logger.hpp>

#include <algorithm>
#include <cmath>
#include <utility>

using namespace loki;

namespace loki::geodesy {

namespace {

enum Column : std::size_t { NAME, LATITUDE, LONGITUDE, EAST, NORTH, SIGMA_EAST, SIGMA_NORTH, CORRELATION,
                            PLATE, COLUMNS };

const char* ONE_PLATE = "plate";

/// Covariance [mm^2/yr^2] of the velocity with the added error.
Eigen::Matrix2d velocityCovariance(const Cells& cells, const PlateConfig& c)
{
    Eigen::Matrix2d q = Eigen::Matrix2d::Identity() * c.velocitySigmaMm * c.velocitySigmaMm;
    if (cells.has(SIGMA_EAST) || cells.has(SIGMA_NORTH)) {
        constexpr double MM2_IN_M2 = 1.0e6;     // the shared reader gives metres
        q = MM2_IN_M2 * planCovariance(cells, SIGMA_EAST);
    }
    return q + Eigen::Matrix2d::Identity() * c.addedSigmaMm * c.addedSigmaMm;
}

} // namespace

PlateData loadPlates(const DeformationAppConfig& cfg)
{
    constexpr double   MAX_LATITUDE = 90.0, MAX_LONGITUDE = 360.0;
    const PlateConfig& c = cfg.deformation.plate;
    PlateData          out;
    out.dataset            = std::filesystem::path(c.file).stem().string();
    std::size_t withPlate  = 0;
    readLines(cfg.workspace / "INPUT" / c.file, c.delimiter[0], COLUMNS, [&](const Cells& cells) {
        PlateStation s;
        if (!cells.has(NAME)) throw ParseException(cells.where + ": the name of the station is missing.");
        s.name = cells.text[NAME];
        if (std::any_of(out.stations.begin(), out.stations.end(),
                        [&s](const PlateStation& o) { return o.name == s.name; })) {
            throw DataException(cells.where + ": station '" + s.name + "' is twice in the file.");
        }
        s.latDeg = cells.number(LATITUDE, "the latitude");
        s.lonDeg = cells.number(LONGITUDE, "the longitude");
        if (std::abs(s.latDeg) > MAX_LATITUDE || std::abs(s.lonDeg) > MAX_LONGITUDE) {
            throw ParseException(cells.where + ": the latitude must be in [-90, 90] and the longitude in "
                                 "[-360, 360] degrees.");
        }
        if (cells.has(EAST) || cells.has(NORTH)) {
            s.velocity.emplace(cells.number(EAST, "the velocity to the east"),
                               cells.number(NORTH, "the velocity to the north"));
            s.covariance = velocityCovariance(cells, c);
        }
        std::string plate = ONE_PLATE;
        if (cells.has(PLATE)) {
            plate = cells.text[PLATE];
            ++withPlate;
        }
        const auto it = std::find(out.plates.begin(), out.plates.end(), plate);
        s.plate       = static_cast<std::size_t>(it - out.plates.begin());
        if (it == out.plates.end()) out.plates.push_back(plate);
        out.stations.push_back(std::move(s));
    });
    if (out.stations.empty()) throw DataException("No stations in '" + c.file + "'.");
    if (withPlate != 0 && withPlate != out.stations.size()) {
        throw DataException("Some stations in '" + c.file + "' have no plate. Give it to all of them, or to none.");
    }
    for (const std::string& name : c.excludedStations) {
        const auto it = std::find_if(out.stations.begin(), out.stations.end(),
                                     [&name](const PlateStation& s) { return s.name == name; });
        if (it == out.stations.end()) {
            throw ConfigException("deformation.plate.excluded_stations: '" + name + "' is not in the file.");
        }
        it->excluded = true;
    }
    LOKI_INFO("PlateLoader: " + std::to_string(out.stations.size()) + " stations, "
              + std::to_string(out.plates.size()) + " plates");
    return out;
}

} // namespace loki::geodesy
