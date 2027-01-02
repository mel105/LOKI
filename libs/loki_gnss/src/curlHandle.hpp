#pragma once

/**
 * @file curlHandle.hpp
 * @brief Settings of libcurl shared by the downloads of loki_gnss (internal).
 */

#include <loki/core/exceptions.hpp>
#include <loki/core/version.hpp>
#include <loki/gnss/gnssDownloader.hpp>

#include <cstdlib>
#include <fstream>
#include <memory>
#include <mutex>
#include <string>

#ifdef LOKI_GNSS_HAVE_CURL
#include <curl/curl.h>
#endif

namespace loki::gnss::curltools {

inline std::string envOr(const char* name)
{
    const char* v = std::getenv(name);
    return v ? std::string(v) : std::string{};
}

#ifdef LOKI_GNSS_HAVE_CURL

inline constexpr long CONNECT_TIMEOUT_S = 30;
inline constexpr long MAX_REDIRECTS     = 10;
inline constexpr long STALL_SPEED_BPS   = 1;       // below this speed for stallTimeout -> abort
inline constexpr std::size_t MAX_LISTING_BYTES = 8U * 1024U * 1024U;

inline void globalInitCurl()
{
    static std::once_flag once;
    std::call_once(once, [] {
        if (curl_global_init(CURL_GLOBAL_DEFAULT) != CURLE_OK)
            throw IoException("GnssDownloader: curl_global_init failed.");
    });
}

using CurlHandle = std::unique_ptr<CURL, decltype(&curl_easy_cleanup)>;

inline std::size_t writeToStream(char* ptr, std::size_t size, std::size_t nmemb, void* userdata)
{
    auto* out = static_cast<std::ofstream*>(userdata);
    out->write(ptr, static_cast<std::streamsize>(size * nmemb));
    return out->good() ? size * nmemb : 0;
}

inline std::size_t writeToString(char* ptr, std::size_t size, std::size_t nmemb, void* userdata)
{
    auto* out = static_cast<std::string*>(userdata);
    const std::size_t n = size * nmemb;
    if (out->size() + n > MAX_LISTING_BYTES) return 0;
    out->append(ptr, n);
    return n;
}

inline CurlHandle makeHandle(const std::string& url, long stallTimeoutS, const std::string& netrc)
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
inline std::string transferError(CURL* h, CURLcode rc)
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

} // namespace loki::gnss::curltools
