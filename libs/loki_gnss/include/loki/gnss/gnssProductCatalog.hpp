#pragma once

#include <loki/gnss/gnssConfig.hpp>

#include <filesystem>
#include <string>
#include <vector>

namespace loki::gnss {

/**
 * @brief GNSS input products known to the downloader and path resolver.
 */
enum class GnssProduct {
    OBS,    ///< RINEX 3 observations (Hatanaka + gzip, .crx.gz)
    NAV,    ///< RINEX 3 mixed broadcast navigation (.rnx.gz)
    SP3,    ///< Precise orbits (.SP3.gz)
    CLK,    ///< Precise clocks (.CLK.gz)
    OSB,    ///< Observable-specific signal biases (.BIA.gz)
    ANTEX,  ///< Antenna phase centre model (igs20.atx)
    VMF3,   ///< VMF3 troposphere grids, 4 files per day
    TRO,    ///< Official troposphere of EUREF (a week) and CODE (a day), SINEX_TRO
    ION     ///< Global maps of the ionosphere of CODE, IONEX
};

/// Tags of the two sources of GnssProduct::TRO.
inline constexpr const char* TRO_EUREF = "EUREF";
inline constexpr const char* TRO_CODE  = "CODE";

/**
 * @brief Converts a product to its config / CLI name ("obs", "nav", ...).
 */
std::string productName(GnssProduct product);

/**
 * @brief Parses a config / CLI product name. Throws ConfigException if unknown.
 */
GnssProduct productFromName(const std::string& name);

/**
 * @brief Calendar fields of one processing day.
 */
struct ProductDate {
    int year    {0};
    int doy     {0};
    int month   {0};
    int day     {0};
    int gpsWeek {0};
    int gpsDow  {0};  ///< Day of GPS week, 0 = Sunday.

    /**
     * @brief Builds the date from year and day of year. Throws ConfigException
     *        when the year or day of year is out of range.
     */
    static ProductDate fromYearDoy(int year, int doy);

    /**
     * @brief Parses an ISO date "YYYY-MM-DD". Throws ConfigException on error.
     */
    static ProductDate fromIsoDate(const std::string& iso);

    /// @brief Days since the GPS epoch (1980-01-06) of a GPS time.
    static long long gpsDayNumber(int gpsWeek, double sow);

    /// @brief Builds the date from the number of days since the GPS epoch.
    static ProductDate fromGpsDayNumber(long long dayNumber);
};

/**
 * @brief One way of obtaining a local file: its name and the URL to fetch.
 */
struct ProductCandidate {
    std::string fileName;  ///< Local file name (same as the remote one).
    std::string url;       ///< Full remote URL.
    std::string tag;       ///< Product family, e.g. "COD0MGXFIN", used to pair SP3 with CLK.
};

/**
 * @brief One local file that is needed, with alternative sources in priority order.
 */
struct ProductRequest {
    GnssProduct                   product;
    std::filesystem::path         destDir;     ///< Absolute target directory.
    std::vector<ProductCandidate> candidates;  ///< Tried in order until one succeeds.
};

/**
 * @brief Catalog of GNSS product file names, local directories and remote URLs.
 *
 * Encodes the directory layout of the LOKI GNSS data directory:
 * @code
 *   obs/YYYY/DDD/<sta4 lowercase>/   nav/YYYY/DDD/   sp3/YYYY/DDD/
 *   clk/YYYY/DDD/   bias/   antex/   vmf3/YYYY/
 * @endcode
 * and the remote archives (BKG, EUREF, CODE, CDDIS, IGS, TU Wien) from which
 * each product can be fetched. The class performs no network access.
 */
class GnssProductCatalog {
public:
    /**
     * @brief Creates a catalog for one station and day.
     * @param dataDir    Root of the GNSS data directory.
     * @param station    4-char station code or 9-char RINEX 3 ID.
     * @param stationId  9-char RINEX 3 ID (may be empty when not yet known).
     * @param date       Processing day.
     * @param orbitProducts SP3+CLK product families in priority order.
     */
    GnssProductCatalog(std::filesystem::path   dataDir,
                       const std::string&      station,
                       std::string             stationId,
                       ProductDate             date,
                       std::vector<std::string> orbitProducts);

    /**
     * @brief Returns the local files needed for a product and their sources.
     *
     * VMF3 yields four requests (H00, H06, H12, H18), TRO two (EUREF, CODE); all other products one.
     * OBS needs a known station ID; without one the request has no candidates.
     */
    [[nodiscard]] std::vector<ProductRequest> requests(GnssProduct product) const;

    /**
     * @brief Returns the first existing local file for a product, or an empty path.
     *
     * For SP3 and CLK only the given product family is considered (empty tag =
     * any family). For OBS without a known station ID the observation
     * directory is scanned for a daily 30 s file of the 4-char station.
     */
    [[nodiscard]] std::filesystem::path findLocal(GnssProduct product,
                                                  const std::string& tag = {}) const;

    /**
     * @brief Returns the first orbit family whose SP3 and CLK both exist locally,
     *        or an empty string.
     */
    [[nodiscard]] std::string findLocalOrbitFamily() const;

    /// @brief Remote directories listing daily observation files (for station ID lookup).
    [[nodiscard]] std::vector<std::string> obsListingUrls() const;

    /// @brief 4-char station code in upper case.
    [[nodiscard]] const std::string& station4() const { return m_station4; }

    /// @brief 9-char station ID, empty if unknown.
    [[nodiscard]] const std::string& stationId() const { return m_stationId; }

    /// @brief Sets the 9-char station ID (e.g. after lookup in a remote listing).
    void setStationId(const std::string& stationId);

    /// @brief Processing day.
    [[nodiscard]] const ProductDate& date() const { return m_date; }

    /// @brief Orbit product families in priority order.
    [[nodiscard]] const std::vector<std::string>& orbitProducts() const { return m_orbitProducts; }

private:
    std::filesystem::path    m_dataDir;
    std::string              m_station4;
    std::string              m_stationId;
    ProductDate              m_date;
    std::vector<std::string> m_orbitProducts;

    [[nodiscard]] std::string _yyyy() const;
    [[nodiscard]] std::string _ddd() const;
    [[nodiscard]] std::string _week() const;
    [[nodiscard]] std::string _longNameDay() const;  ///< YYYYDDD0000

    [[nodiscard]] ProductRequest _obs()   const;
    [[nodiscard]] ProductRequest _nav()   const;
    [[nodiscard]] ProductRequest _orbit(GnssProduct product) const;
    [[nodiscard]] ProductRequest _osb()   const;
    [[nodiscard]] ProductRequest _antex() const;
    [[nodiscard]] std::vector<ProductRequest> _vmf3() const;
    [[nodiscard]] std::vector<ProductRequest> _tro()  const;
    [[nodiscard]] ProductRequest _ion() const;
};

/**
 * @brief Fills empty product paths of a GNSS config from the data directory.
 *
 * Touches nav_file, obs_file, ppp.sp3_file, ppp.clk_file, ppp.osb_file and
 * ppp.antex_file. Paths that are already set are kept. SP3 and CLK are always
 * taken from the same product family.
 *
 * When the session continues on other days, extraDays lists them and
 * cfg.extraDays gets the NAV, SP3 and CLK file of each day. The product family
 * is then one that is available for all days. A file that is not found is
 * left empty.
 *
 * @param cfg        GNSS configuration (modified in place).
 * @param extraDays  Days after cfg.year / cfg.doy covered by the OBS files.
 * @return           Log lines describing each path that was filled.
 */
std::vector<std::string> resolveProductPaths(GnssConfig& cfg,
                                             const std::vector<ProductDate>& extraDays = {});

/**
 * @brief Builds a catalog from the GNSS config (station, year, doy, download block).
 *
 * With an explicit gnss.obs_file the station is only a label and need not be a
 * 4-char station code.
 */
GnssProductCatalog makeCatalog(const GnssConfig& cfg);

/**
 * @brief Products needed by a task: parse/spp -> obs, nav; ppp -> + sp3, clk, osb, antex.
 */
std::vector<GnssProduct> productsForTask(const std::string& task);

/// @brief True when the SPP of this config corrects the ionosphere by maps and no files are given.
bool needsIonexMaps(const GnssConfig& cfg);

} // namespace loki::gnss
