#include <loki/gnss/gnssDownloader.hpp>

#include <loki/core/exceptions.hpp>
#include <loki/core/logger.hpp>
#include <loki/core/version.hpp>

#ifdef LOKI_GNSS_HAVE_CURL
#include <curl/curl.h>
#endif

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <fstream>
#include <memory>
#include <mutex>
#include <regex>
#include <system_error>

using namespace loki;

namespace loki::gnss {

namespace {

constexpr long CONNECT_TIMEOUT_S = 30;
constexpr long MAX_REDIRECTS     = 10;
constexpr long STALL_SPEED_BPS   = 1;       // below this speed for stallTimeout -> abort
constexpr std::size_t MAX_LISTING_BYTES = 8U * 1024U * 1024U;
constexpr std::size_t SNIFF_BYTES = 512;
constexpr unsigned char GZIP_MAGIC_0 = 0x1f;
constexpr unsigned char GZIP_MAGIC_1 = 0x8b;

std::string lowerStr(std::string s)
{
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

bool endsWith(const std::string& s, const std::string& suffix)
{
    return s.size() >= suffix.size()
        && s.compare(s.size() - suffix.size(), suffix.size(), suffix) == 0;
}

std::string envOr(const char* name)
{
    const char* v = std::getenv(name);
    return v ? std::string(v) : std::string{};
}

/// Locates the netrc file libcurl should read (NASA Earthdata credentials).
std::string findNetrc()
{
    const std::string netrcEnv = envOr("NETRC");
    if (!netrcEnv.empty()) return netrcEnv;
    std::vector<std::filesystem::path> candidates;
    for (const char* var : {"HOME", "USERPROFILE"}) {
        const std::string home = envOr(var);
        if (home.empty()) continue;
        candidates.emplace_back(std::filesystem::path(home) / ".netrc");
        candidates.emplace_back(std::filesystem::path(home) / "_netrc");
    }
    std::error_code ec;
    for (const auto& c : candidates)
        if (std::filesystem::is_regular_file(c, ec)) return c.string();
    return {};
}

#ifdef LOKI_GNSS_HAVE_CURL

void globalInitCurl()
{
    static std::once_flag once;
    std::call_once(once, [] {
        if (curl_global_init(CURL_GLOBAL_DEFAULT) != CURLE_OK)
            throw IoException("GnssDownloader: curl_global_init failed.");
    });
}

using CurlHandle = std::unique_ptr<CURL, decltype(&curl_easy_cleanup)>;

std::size_t writeToStream(char* ptr, std::size_t size, std::size_t nmemb, void* userdata)
{
    auto* out = static_cast<std::ofstream*>(userdata);
    out->write(ptr, static_cast<std::streamsize>(size * nmemb));
    return out->good() ? size * nmemb : 0;
}

std::size_t writeToString(char* ptr, std::size_t size, std::size_t nmemb, void* userdata)
{
    auto* out = static_cast<std::string*>(userdata);
    const std::size_t n = size * nmemb;
    if (out->size() + n > MAX_LISTING_BYTES) return 0;
    out->append(ptr, n);
    return n;
}

CurlHandle makeHandle(const std::string& url, long stallTimeoutS, const std::string& netrc)
{
    CurlHandle h(curl_easy_init(), &curl_easy_cleanup);
    if (!h) throw IoException("GnssDownloader: curl_easy_init failed.");
    static const std::string userAgent = std::string("loki_gnss/") + VERSION_STRING;

    curl_easy_setopt(h.get(), CURLOPT_URL, url.c_str());
    curl_easy_setopt(h.get(), CURLOPT_USERAGENT, userAgent.c_str());
    curl_easy_setopt(h.get(), CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(h.get(), CURLOPT_MAXREDIRS, MAX_REDIRECTS);
    curl_easy_setopt(h.get(), CURLOPT_FAILONERROR, 1L);
    curl_easy_setopt(h.get(), CURLOPT_CONNECTTIMEOUT, CONNECT_TIMEOUT_S);
    curl_easy_setopt(h.get(), CURLOPT_LOW_SPEED_LIMIT, STALL_SPEED_BPS);
    curl_easy_setopt(h.get(), CURLOPT_LOW_SPEED_TIME, stallTimeoutS);
    // In-memory cookie engine: NASA Earthdata login sets a session cookie
    // during the redirect chain cddis -> urs.earthdata -> cddis.
    curl_easy_setopt(h.get(), CURLOPT_COOKIEFILE, "");
    curl_easy_setopt(h.get(), CURLOPT_NETRC, static_cast<long>(CURL_NETRC_OPTIONAL));
    if (!netrc.empty())
        curl_easy_setopt(h.get(), CURLOPT_NETRC_FILE, netrc.c_str());
    curl_easy_setopt(h.get(), CURLOPT_HTTPAUTH, static_cast<long>(CURLAUTH_BASIC));

    const std::string caBundle = envOr("CURL_CA_BUNDLE");
    if (!caBundle.empty())
        curl_easy_setopt(h.get(), CURLOPT_CAINFO, caBundle.c_str());
#ifdef _WIN32
    // Use the Windows certificate store; MSYS2 libcurl has no fixed CA path.
    curl_easy_setopt(h.get(), CURLOPT_SSL_OPTIONS, static_cast<long>(CURLSSLOPT_NATIVE_CA));
#endif
    return h;
}

// Error text with the HTTP status and the host that answered. The host may differ
// from the requested one after redirects (cddis -> urs.earthdata.nasa.gov).
std::string transferError(CURL* h, CURLcode rc)
{
    long status = 0;
    curl_easy_getinfo(h, CURLINFO_RESPONSE_CODE, &status);
    const char* effective = nullptr;
    curl_easy_getinfo(h, CURLINFO_EFFECTIVE_URL, &effective);
    const std::string host = urlHost(effective != nullptr ? effective : "");
    if (rc == CURLE_HTTP_RETURNED_ERROR)
        return httpErrorText(status, host);
    return std::string(curl_easy_strerror(rc)) + (host.empty() ? "" : " [" + host + "]");
}

#endif // LOKI_GNSS_HAVE_CURL

const char* statusText(DownloadOutcome::Status s)
{
    switch (s) {
        case DownloadOutcome::Status::EXISTING:   return "exists";
        case DownloadOutcome::Status::DOWNLOADED: return "downloaded";
        case DownloadOutcome::Status::PLANNED:    return "planned";
        case DownloadOutcome::Status::FAILED:     return "FAILED";
    }
    return "?";
}

} // namespace

// =============================================================================
//  Free helpers
// =============================================================================

std::string urlHost(const std::string& url)
{
    const auto scheme = url.find("://");
    if (scheme == std::string::npos) return {};
    const auto begin = scheme + 3;
    std::string host = url.substr(begin, url.find_first_of("/?#", begin) - begin);
    const auto at = host.rfind('@');
    return at == std::string::npos ? host : host.substr(at + 1);
}

std::string httpErrorText(long status, const std::string& host)
{
    constexpr long HTTP_UNAUTHORIZED = 401;
    constexpr long HTTP_FORBIDDEN    = 403;
    constexpr long HTTP_NOT_FOUND    = 404;
    std::string s = "HTTP " + std::to_string(status) + " from " + host;
    if (status == HTTP_UNAUTHORIZED)   s += ": login rejected, check user and password in .netrc";
    else if (status == HTTP_FORBIDDEN) s += ": access denied";
    else if (status == HTTP_NOT_FOUND) s += ": file not found on the server";
    return s;
}

bool checkDownloadedFile(const std::filesystem::path& path, std::string& error)
{
    std::error_code ec;
    const auto size = std::filesystem::file_size(path, ec);
    if (ec || size == 0) { error = "empty file"; return false; }

    std::ifstream in(path, std::ios::binary);
    std::string head(SNIFF_BYTES, '\0');
    in.read(head.data(), static_cast<std::streamsize>(head.size()));
    head.resize(static_cast<std::size_t>(in.gcount()));

    const std::string name = path.filename().string();
    const std::string base = endsWith(name, ".part") ? name.substr(0, name.size() - 5) : name;
    if (endsWith(lowerStr(base), ".gz")) {
        if (head.size() < 2
            || static_cast<unsigned char>(head[0]) != GZIP_MAGIC_0
            || static_cast<unsigned char>(head[1]) != GZIP_MAGIC_1) {
            error = "not a gzip file (server returned a web page - login required?)";
            return false;
        }
        return true;
    }
    const auto first = head.find_first_not_of(" \t\r\n");
    if (first != std::string::npos && head[first] == '<') {
        const std::string lc = lowerStr(head.substr(first, 16));
        if (lc.rfind("<!doctype", 0) == 0 || lc.rfind("<html", 0) == 0) {
            error = "server returned a web page instead of the file";
            return false;
        }
    }
    return true;
}

std::string findStationIdInListing(const std::string& listing,
                                   const std::string& station4,
                                   const ProductDate& date)
{
    std::string yyyy = std::to_string(date.year);
    std::string ddd  = std::to_string(date.doy);
    ddd.insert(0, 3 - std::min<std::size_t>(3, ddd.size()), '0');
    const std::regex re("(" + station4 + R"(\d\d[A-Z]{3})_[A-Z]_)" + yyyy + ddd
                        + R"(0000_01D_30S_MO\.crx\.gz)");
    std::smatch m;
    if (std::regex_search(listing, m, re)) return m[1].str();
    return {};
}

// =============================================================================
//  GnssDownloader
// =============================================================================

GnssDownloader::GnssDownloader(const GnssConfig& cfg)
    : m_catalog(makeCatalog(cfg))
    , m_overwrite(cfg.download.overwrite)
    , m_stallTimeoutS(cfg.download.stallTimeoutS)
    , m_netrcFile(findNetrc())
{
    if (cfg.download.products.empty()) {
        m_products = productsForTask(cfg.task);
    } else {
        for (const auto& name : cfg.download.products) {
            const GnssProduct p = productFromName(name);
            if (std::find(m_products.begin(), m_products.end(), p) == m_products.end())
                m_products.push_back(p);
        }
    }
    // The user's own observations are never looked up on a server.
    m_ownObs = !cfg.obsFile.empty();
    if (m_ownObs) std::erase(m_products, GnssProduct::OBS);
}

bool GnssDownloader::available()
{
#ifdef LOKI_GNSS_HAVE_CURL
    return true;
#else
    return false;
#endif
}

std::vector<DownloadOutcome> GnssDownloader::run(bool dryRun)
{
    if (!available() && !dryRun)
        throw IoException("GnssDownloader: loki_gnss was built without libcurl. "
                          "Install libcurl (MSYS2: pacman -S mingw-w64-ucrt-x86_64-curl, "
                          "Ubuntu: apt install libcurl4-openssl-dev) and rebuild.");

    const auto& d = m_catalog.date();
    auto two = [](int v) { return (v < 10 ? "0" : "") + std::to_string(v); };
    LOKI_INFO("Download: " + (m_ownObs ? std::string("products for the OBS file")
                                       : "station " + m_catalog.station4()) + ", " + std::to_string(d.year)
              + "-" + two(d.month) + "-" + two(d.day)
              + " (DOY " + std::to_string(d.doy) + ", GPS week "
              + std::to_string(d.gpsWeek) + ")");
    LOKI_INFO(m_netrcFile.empty()
              ? std::string("Download: no .netrc found -- NASA CDDIS sources will be skipped.")
              : "Download: using credentials file " + m_netrcFile);

    std::vector<DownloadOutcome> out;
    bool orbitsDone = false;
    for (const GnssProduct p : m_products) {
        if (p == GnssProduct::SP3 || p == GnssProduct::CLK) {
            if (orbitsDone) continue;
            orbitsDone = true;
            auto o = _obtainOrbits(dryRun);
            out.insert(out.end(), o.begin(), o.end());
            continue;
        }
        if (p == GnssProduct::OBS) _resolveStationId(dryRun);
        for (const auto& req : m_catalog.requests(p))
            out.push_back(_obtain(req, dryRun));
    }

    for (const auto& o : out) {
        const std::string line = "Download: " + productName(o.product) + " "
            + statusText(o.status) + ": "
            + (o.file.empty() ? std::string{} : o.file.filename().string() + "  ")
            + o.source;
        if (o.status == DownloadOutcome::Status::FAILED) LOKI_WARNING(line);
        else                                             LOKI_INFO(line);
    }
    return out;
}

void GnssDownloader::_resolveStationId(bool dryRun)
{
    if (!m_catalog.stationId().empty()) return;
    // A local file already tells the ID.
    const auto local = m_catalog.findLocal(GnssProduct::OBS);
    if (!local.empty()) {
        m_catalog.setStationId(local.filename().string().substr(0, 9));
        return;
    }
    if (dryRun && !available()) return;
    for (const auto& url : m_catalog.obsListingUrls()) {
        std::string listing;
        std::string err;
        if (!_fetchText(url, listing, err)) {
            LOKI_WARNING("Download: cannot read listing " + url + " (" + err + ")");
            continue;
        }
        const std::string id = findStationIdInListing(listing, m_catalog.station4(),
                                                      m_catalog.date());
        if (!id.empty()) {
            LOKI_INFO("Download: station ID " + id + " found in " + url);
            m_catalog.setStationId(id);
            return;
        }
    }
    LOKI_WARNING("Download: 9-char station ID for " + m_catalog.station4()
                 + " not found in BKG listings. Set gnss.download.station_id "
                   "(e.g. \"GOPE00CZE\").");
}

DownloadOutcome GnssDownloader::_obtain(const ProductRequest& req, bool dryRun,
                                        const std::string& tag)
{
    DownloadOutcome o{req.product, DownloadOutcome::Status::FAILED, {}, {}};

    if (!m_overwrite) {
        for (const auto& c : req.candidates) {
            if (!tag.empty() && c.tag != tag) continue;
            const auto p = req.destDir / c.fileName;
            std::error_code ec;
            if (std::filesystem::is_regular_file(p, ec) && std::filesystem::file_size(p, ec) > 0) {
                o.status = DownloadOutcome::Status::EXISTING;
                o.file   = p;
                o.source = "local";
                return o;
            }
        }
    }

    if (req.candidates.empty()) {
        o.source = "no source (station ID unknown)";
        return o;
    }

    std::string errors;
    for (const auto& c : req.candidates) {
        if (!tag.empty() && c.tag != tag) continue;
        const auto dest = req.destDir / c.fileName;
        if (c.url.rfind("https://cddis.", 0) == 0 && m_netrcFile.empty()) {
            errors += " | " + c.url + ": skipped (no .netrc)";
            continue;
        }
        if (dryRun) {
            o.status = DownloadOutcome::Status::PLANNED;
            o.file   = dest;
            o.source = c.url;
            return o;
        }
        std::string err;
        LOKI_INFO("Download: " + c.url);
        if (_fetchFile(c.url, dest, err)) {
            o.status = DownloadOutcome::Status::DOWNLOADED;
            o.file   = dest;
            o.source = c.url;
            return o;
        }
        LOKI_WARNING("Download: failed " + c.url + " (" + err + ")");
        errors += " | " + c.url + ": " + err;
    }
    o.source = errors.empty() ? std::string("no source") : errors.substr(3);
    return o;
}

std::vector<DownloadOutcome> GnssDownloader::_obtainOrbits(bool dryRun)
{
    const auto sp3Req = m_catalog.requests(GnssProduct::SP3).front();
    const auto clkReq = m_catalog.requests(GnssProduct::CLK).front();

    std::vector<DownloadOutcome> lastFailure;
    for (const auto& fam : m_catalog.orbitProducts()) {
        DownloadOutcome sp3 = _obtain(sp3Req, dryRun, fam);
        if (sp3.status == DownloadOutcome::Status::FAILED) {
            lastFailure = {sp3};
            continue;
        }
        DownloadOutcome clk = _obtain(clkReq, dryRun, fam);
        if (clk.status == DownloadOutcome::Status::FAILED) {
            lastFailure = {sp3, clk};
            continue;
        }
        if (fam == "IGS0OPSFIN")
            LOKI_WARNING("Download: using IGS final orbits/clocks (GPS only).");
        return {sp3, clk};
    }
    // Report both products as failed when no family delivered a pair.
    DownloadOutcome sp3Fail{GnssProduct::SP3, DownloadOutcome::Status::FAILED, {},
                            "no orbit product family delivered SP3 + CLK"};
    DownloadOutcome clkFail{GnssProduct::CLK, DownloadOutcome::Status::FAILED, {},
                            sp3Fail.source};
    for (const auto& f : lastFailure) {
        if (f.status != DownloadOutcome::Status::FAILED) continue;
        if (f.product == GnssProduct::SP3) sp3Fail.source = f.source;
        else                               clkFail.source = f.source;
    }
    return {sp3Fail, clkFail};
}

#ifdef LOKI_GNSS_HAVE_CURL

bool GnssDownloader::_fetchFile(const std::string& url, const std::filesystem::path& dest,
                                std::string& error) const
{
    globalInitCurl();
    std::error_code ec;
    std::filesystem::create_directories(dest.parent_path(), ec);
    if (ec) { error = "cannot create " + dest.parent_path().string(); return false; }

    const std::filesystem::path part = dest.string() + ".part";
    CURLcode rc = CURLE_OK;
    std::string failure;
    {
        std::ofstream out(part, std::ios::binary | std::ios::trunc);
        if (!out) { error = "cannot write " + part.string(); return false; }
        CurlHandle h = makeHandle(url, m_stallTimeoutS, m_netrcFile);
        curl_easy_setopt(h.get(), CURLOPT_WRITEFUNCTION, &writeToStream);
        curl_easy_setopt(h.get(), CURLOPT_WRITEDATA, &out);
        rc = curl_easy_perform(h.get());
        if (rc != CURLE_OK) failure = transferError(h.get(), rc);
        out.close();
    }
    if (rc != CURLE_OK) {
        error = failure;
        std::filesystem::remove(part, ec);
        return false;
    }
    if (!checkDownloadedFile(part, error)) {
        std::filesystem::remove(part, ec);
        return false;
    }
    std::filesystem::rename(part, dest, ec);
    if (ec) {
        // rename() fails on Windows when the target exists (overwrite mode).
        std::filesystem::remove(dest, ec);
        std::filesystem::rename(part, dest, ec);
        if (ec) { error = "cannot rename " + part.string(); return false; }
    }
    return true;
}

bool GnssDownloader::_fetchText(const std::string& url, std::string& text,
                                std::string& error) const
{
    globalInitCurl();
    CurlHandle h = makeHandle(url, m_stallTimeoutS, m_netrcFile);
    curl_easy_setopt(h.get(), CURLOPT_WRITEFUNCTION, &writeToString);
    curl_easy_setopt(h.get(), CURLOPT_WRITEDATA, &text);
    const CURLcode rc = curl_easy_perform(h.get());
    if (rc != CURLE_OK) { error = transferError(h.get(), rc); return false; }
    return true;
}

#else

bool GnssDownloader::_fetchFile(const std::string& /*url*/, const std::filesystem::path& /*dest*/,
                                std::string& error) const
{
    error = "built without libcurl";
    return false;
}

bool GnssDownloader::_fetchText(const std::string& /*url*/, std::string& /*text*/,
                                std::string& error) const
{
    error = "built without libcurl";
    return false;
}

#endif // LOKI_GNSS_HAVE_CURL

} // namespace loki::gnss
