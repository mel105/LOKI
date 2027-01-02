#pragma once

#include <loki/gnss/gnssProductCatalog.hpp>

#include <filesystem>
#include <string>

namespace loki::gnss {

/// @brief Address and personal key of the Climate Data Store.
struct CdsAccess {
    std::string url;
    std::string key;        ///< Like a password: it never goes to a log or to another server.
    std::string file;       ///< Where the key was found.
};

/**
 * @brief Reads the file .cdsapirc, the same as for the Python package cdsapi.
 *
 * Two lines "url: ..." and "key: ...". The file is the one in CDSAPI_RC or in
 * the home folder (HOME, USERPROFILE).
 *
 * @return Empty key when there is no file.
 * @throws ParseException when the file has no key or its address is not https.
 */
CdsAccess findCdsAccess();

/// @brief The same from a given file.
CdsAccess readCdsAccess(const std::filesystem::path& file);

/// @brief One request for the Climate Data Store.
struct CdsRequest {
    std::string dataset;
    std::string body;           ///< JSON.
    std::string extension;      ///< Of the wanted file, when it comes in a ZIP.
};

/// @brief Days and place of a profile of ERA5.
struct Era5Request {
    double      latDeg{0.0}, lonDeg{0.0};
    ProductDate first, last;        ///< Both days are included.

    /// @brief Body of the request for the Climate Data Store (JSON).
    [[nodiscard]] std::string body() const;

    /// @brief Name of the local file; places with the same grid point share it.
    [[nodiscard]] std::string fileName() const;

    /// @brief Data set reanalysis-era5-pressure-levels-timeseries.
    [[nodiscard]] CdsRequest request() const;
};

/**
 * @brief Area of ERA5: 13 pressure levels every 3 hours and the heights of the terrain, both GRIB.
 *
 * The borders are moved outwards to the grid of 0.25 degrees.
 */
struct Era5AreaRequest {
    double      northDeg{0.0}, westDeg{0.0}, southDeg{0.0}, eastDeg{0.0};
    ProductDate first, last;        ///< Both days are included.

    /// @brief Data set reanalysis-era5-pressure-levels.
    [[nodiscard]] CdsRequest levels() const;

    /// @brief Geopotential of the ground from reanalysis-era5-single-levels, it does not change in time.
    [[nodiscard]] CdsRequest terrain() const;

    [[nodiscard]] std::string levelsFileName() const;
    [[nodiscard]] std::string terrainFileName() const;
};

/**
 * @brief Downloads ERA5 from the Copernicus Climate Data Store.
 *
 * One point comes as CSV (13 levels, every 6 hours, the nearest point of the grid of
 * 0.25 degrees), an area as GRIB. The request is put in a queue, so the program asks
 * for its state until it is ready.
 */
class CdsClient {
public:
    explicit CdsClient(CdsAccess access) : m_access(std::move(access)) {}

    /**
     * @brief Downloads one file.
     * @throws IoException with the reason given by the server, e.g. a licence that was not accepted.
     */
    void download(const CdsRequest& request, const std::filesystem::path& dest) const;

private:
    CdsAccess m_access;
};

} // namespace loki::gnss
