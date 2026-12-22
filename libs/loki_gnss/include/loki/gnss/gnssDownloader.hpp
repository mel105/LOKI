#pragma once

#include <loki/gnss/gnssProductCatalog.hpp>
#include <loki/gnss/gnssConfig.hpp>

#include <filesystem>
#include <string>
#include <vector>

namespace loki::gnss {

/**
 * @brief Result of obtaining one local product file.
 */
struct DownloadOutcome {
    /// @brief What happened to the file.
    enum class Status {
        EXISTING,    ///< File was already present, nothing downloaded.
        DOWNLOADED,  ///< File was downloaded.
        PLANNED,     ///< Dry run: file would be downloaded.
        FAILED       ///< No source delivered the file.
    };

    GnssProduct           product;
    Status                status;
    std::filesystem::path file;     ///< Local file (empty when FAILED).
    std::string           source;   ///< URL used, or the reason of failure.
};

/**
 * @brief Downloads the GNSS products needed by loki_gnss for one station and day.
 *
 * Uses the archive list of GnssProductCatalog and fetches files with libcurl
 * (HTTPS and anonymous FTP). Files already present are kept unless
 * download.overwrite is set. SP3 and CLK are always taken from the same
 * analysis centre. Downloads go to a ".part" file that is renamed only after
 * the content was checked (gzip magic bytes, no HTML login page).
 *
 * NASA CDDIS requires a NASA Earthdata account. Credentials are read by
 * libcurl from ~/.netrc (or %USERPROFILE%\_netrc on Windows); without them
 * CDDIS sources simply fail and the next source is tried.
 */
class GnssDownloader {
public:
    /**
     * @brief Creates a downloader for the station and day in the GNSS config.
     * @param cfg  GNSS configuration (station, year, doy, download block).
     */
    explicit GnssDownloader(const GnssConfig& cfg);

    /**
     * @brief Downloads all requested products.
     * @param dryRun  When true, only report what would be downloaded.
     * @return        One outcome per local file.
     */
    std::vector<DownloadOutcome> run(bool dryRun);

    /// @brief True when the library was built with libcurl support.
    [[nodiscard]] static bool available();

    /// @brief Products to download (from download.products or the task).
    [[nodiscard]] const std::vector<GnssProduct>& products() const { return m_products; }

private:
    GnssProductCatalog       m_catalog;
    std::vector<GnssProduct> m_products;
    bool                     m_overwrite;
    bool                     m_ownObs{false};  ///< gnss.obs_file is set: no station lookup.
    int                      m_stallTimeoutS;
    std::string              m_netrcFile;

    void _resolveStationId(bool dryRun);
    DownloadOutcome _obtain(const ProductRequest& req, bool dryRun,
                            const std::string& tag = {});
    std::vector<DownloadOutcome> _obtainOrbits(bool dryRun);
    bool _fetchFile(const std::string& url, const std::filesystem::path& dest,
                    std::string& error) const;
    bool _fetchText(const std::string& url, std::string& text, std::string& error) const;
};

/**
 * @brief Checks that a downloaded file looks valid.
 *
 * Rejects empty files, HTML pages (e.g. a login page returned with HTTP 200)
 * and files named *.gz that do not start with the gzip magic bytes.
 *
 * @param path   File to check.
 * @param error  Reason of rejection.
 * @return       True when the file is acceptable.
 */
bool checkDownloadedFile(const std::filesystem::path& path, std::string& error);

/**
 * @brief Host part of a URL, without credentials.
 * @param url  Absolute URL.
 * @return     Host name, empty when the URL has no scheme.
 */
std::string urlHost(const std::string& url);

/**
 * @brief Readable text for a failed HTTP transfer, e.g. "HTTP 404 from host: ...".
 * @param status  HTTP status code.
 * @param host    Server that answered (after redirects).
 * @return        Text for the log.
 */
std::string httpErrorText(long status, const std::string& host);

/**
 * @brief Finds a 9-char RINEX 3 station ID in an HTML or FTP directory listing.
 *
 * Looks for a daily 30 s observation file "<STA4>NNCCC_X_<YYYYDDD>0000_01D_30S_MO.crx.gz".
 *
 * @return Station ID, or empty string if not found.
 */
std::string findStationIdInListing(const std::string& listing,
                                   const std::string& station4,
                                   const ProductDate& date);

} // namespace loki::gnss
