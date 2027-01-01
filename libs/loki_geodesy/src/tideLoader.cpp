#include <loki/geodesy/tideLoader.hpp>

#include "textTable.hpp"

#include <loki/core/exceptions.hpp>
#include <loki/core/logger.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <numbers>
#include <utility>

using namespace loki;

namespace loki::geodesy {

namespace {

enum Column : std::size_t { NAME, LATITUDE, LONGITUDE, HEIGHT, COLUMNS };

bool sameName(const std::string& a, const std::string& b)
{
    return std::equal(a.begin(), a.end(), b.begin(), b.end(), [](char x, char y) {
        return std::tolower(static_cast<unsigned char>(x)) == std::tolower(static_cast<unsigned char>(y));
    });
}

/// Warning if the ocean loading was computed for another place.
void checkPlace(const TidePoint& p)
{
    constexpr double RAD = std::numbers::pi / 180.0, KM_IN_DEGREE = 111.2, FAR_KM = 10.0;
    if (!p.ocean->place) return;
    const Eigen::Vector2d d(p.ocean->place->x() - p.place.lat,
                            std::remainder(p.ocean->place->y() - p.place.lon, 360.0) * std::cos(p.place.lat * RAD));
    const double          km = d.norm() * KM_IN_DEGREE;
    if (km > FAR_KM) {
        LOKI_WARNING("TideLoader: the ocean loading of '" + p.name + "' was computed for a place "
                     + std::to_string(std::lround(km)) + " km away.");
    }
}

} // namespace

TideData loadTides(const DeformationAppConfig& cfg)
{
    constexpr double  MAX_LATITUDE = 90.0, MAX_LONGITUDE = 360.0, LOWEST = -12000.0, HIGHEST = 10000.0;
    const TideConfig& c     = cfg.deformation.tide;
    const auto        input = cfg.workspace / "INPUT";
    TideData          out;
    out.dataset = std::filesystem::path(c.file).stem().string();
    readLines(input / c.file, c.delimiter[0], COLUMNS, [&out](const Cells& cells) {
        if (!cells.has(NAME)) throw ParseException(cells.where + ": the name of the point is missing.");
        TidePoint p;
        p.name = cells.text[NAME];
        if (std::any_of(out.points.begin(), out.points.end(),
                        [&p](const TidePoint& o) { return sameName(o.name, p.name); })) {
            throw DataException(cells.where + ": point '" + p.name + "' is twice in the file.");
        }
        p.place.lat = cells.number(LATITUDE, "the latitude");
        p.place.lon = cells.number(LONGITUDE, "the longitude");
        p.place.h   = cells.has(HEIGHT) ? cells.number(HEIGHT, "the height") : 0.0;
        if (std::abs(p.place.lat) > MAX_LATITUDE || std::abs(p.place.lon) > MAX_LONGITUDE) {
            throw ParseException(cells.where + ": the latitude must be in [-90, 90] and the longitude in "
                                 "[-360, 360] degrees.");
        }
        if (p.place.h < LOWEST || p.place.h > HIGHEST) {
            throw ParseException(cells.where + ": the height must be on the surface of the Earth, in metres.");
        }
        out.points.push_back(std::move(p));
    });
    if (out.points.empty()) throw DataException("No points in '" + c.file + "'.");
    if (!c.oceanFile.empty()) {
        const std::vector<OceanLoading> ocean = readBlq(input / c.oceanFile);
        for (TidePoint& p : out.points) {
            const auto it = std::find_if(ocean.begin(), ocean.end(),
                                         [&p](const OceanLoading& o) { return sameName(o.station, p.name); });
            if (it == ocean.end()) {
                throw DataException("Point '" + p.name + "' is not in the ocean loading file '" + c.oceanFile + "'.");
            }
            p.ocean = *it;
            checkPlace(p);
        }
    }
    LOKI_INFO("TideLoader: " + std::to_string(out.points.size()) + " points"
              + (c.oceanFile.empty() ? "" : " with the ocean loading"));
    return out;
}

} // namespace loki::geodesy
