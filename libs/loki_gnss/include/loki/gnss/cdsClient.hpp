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

/// @brief Days and place of a profile of ERA5.
struct Era5Request {
    double      latDeg{0.0}, lonDeg{0.0};
    ProductDate first, last;        ///< Both days are included.

    /// @brief Body of the request for the Climate Data Store (JSON).
    [[nodiscard]] std::string body() const;

    /// @brief Name of the local file; places with the same grid point share it.
    [[nodiscard]] std::string fileName() const;
};

/**
 * @brief Downloads profiles of ERA5 for one point from the Copernicus Climate Data Store.
 *
 * Data set reanalysis-era5-pressure-levels-timeseries: 13 levels, every 6
 * hours, the nearest point of the grid of 0.25 degrees, CSV. The request is put in a queue, so
 * the program asks for its state until it is ready.
 */
class CdsClient {
public:
    explicit CdsClient(CdsAccess access) : m_access(std::move(access)) {}

    /**
     * @brief Downloads a profile.
     * @throws IoException with the reason given by the server, e.g. a licence that was not accepted.
     */
    void download(const Era5Request& request, const std::filesystem::path& dest) const;

private:
    CdsAccess m_access;
};

} // namespace loki::gnss
