#include <loki/gnss/cdsClient.hpp>

#include "curlHandle.hpp"

#include <loki/core/logger.hpp>
#include <loki/gnss/zipReader.hpp>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <iomanip>
#include <sstream>
#include <system_error>
#include <thread>
#include <utility>

using namespace loki;

namespace loki::gnss {

using namespace curltools;

namespace {

constexpr double GRID_DEG = 0.25;

/// Nearest point of the grid; the service takes the same one.
double onGrid(double degrees)
{
    return GRID_DEG * std::round(degrees / GRID_DEG);
}

std::string isoDate(const ProductDate& d)
{
    std::ostringstream o;
    o << std::setfill('0') << std::setw(4) << d.year << "-" << std::setw(2) << d.month << "-" << std::setw(2) << d.day;
    return o.str();
}

/// "N5000" or "E01475" from degrees.
std::string placePart(double value, char plus, char minus, int width)
{
    constexpr double   HUNDREDTHS = 100.0;
    std::ostringstream o;
    o << (value < 0.0 ? minus : plus) << std::setfill('0') << std::setw(width) << std::lround(std::abs(value) * HUNDREDTHS);
    return o.str();
}

/// Borders of an area on the grid.
struct Borders { double north, west, south, east; };

Borders bordersOf(const Era5AreaRequest& r)
{
    constexpr double ROUNDING = 1.0e-6;
    const auto       up   = [](double v) { return GRID_DEG * std::ceil(v / GRID_DEG - ROUNDING); };
    const auto       down = [](double v) { return GRID_DEG * std::floor(v / GRID_DEG + ROUNDING); };
    return {up(r.northDeg), down(r.westDeg), down(r.southDeg), up(r.eastDeg)};
}

std::string areaPart(const Era5AreaRequest& r)
{
    const Borders b = bordersOf(r);
    return placePart(b.north, 'N', 'S', 4) + placePart(b.west, 'E', 'W', 5) + "_" + placePart(b.south, 'N', 'S', 4)
         + placePart(b.east, 'E', 'W', 5);
}

std::string trimmed(const std::string& s)
{
    const auto a = s.find_first_not_of(" \t\r\"'"), b = s.find_last_not_of(" \t\r\"'");
    return a == std::string::npos ? "" : s.substr(a, b - a + 1);
}

#ifdef LOKI_GNSS_HAVE_CURL

constexpr long STALL_TIMEOUT_S = 60;

struct Answer {
    long        status{0};
    std::string text;
};

/// One question to the service; the key goes only to its own server.
Answer ask(const CdsAccess& access, const std::string& path, const std::string& post)
{
    globalInitCurl();
    Answer     out;
    CurlHandle h = makeHandle(access.url + "/retrieve/v1/" + path, STALL_TIMEOUT_S, {});
    std::unique_ptr<curl_slist, decltype(&curl_slist_free_all)> headers(
        curl_slist_append(nullptr, ("PRIVATE-TOKEN: " + access.key).c_str()), &curl_slist_free_all);
    curl_easy_setopt(h.get(), CURLOPT_NETRC, static_cast<long>(CURL_NETRC_IGNORED));
    curl_easy_setopt(h.get(), CURLOPT_FOLLOWLOCATION, 0L);          // a redirection would take the key with it
    curl_easy_setopt(h.get(), CURLOPT_FAILONERROR, 0L);             // the text explains the error
    if (!post.empty()) {
        curl_slist_append(headers.get(), "Content-Type: application/json");
        curl_easy_setopt(h.get(), CURLOPT_COPYPOSTFIELDS, post.c_str());
    }
    curl_easy_setopt(h.get(), CURLOPT_HTTPHEADER, headers.get());
    curl_easy_setopt(h.get(), CURLOPT_WRITEFUNCTION, &writeToString);
    curl_easy_setopt(h.get(), CURLOPT_WRITEDATA, &out.text);
    const CURLcode rc = curl_easy_perform(h.get());
    if (rc != CURLE_OK) throw IoException("Climate Data Store: " + transferError(h.get(), rc));
    curl_easy_getinfo(h.get(), CURLINFO_RESPONSE_CODE, &out.status);
    return out;
}

/// Explanation in an answer with an error.
std::string reasonIn(const Answer& a)
{
    const nlohmann::json j = nlohmann::json::parse(a.text, nullptr, false);
    std::string          out;
    if (j.is_object()) {
        for (const char* key : {"title", "detail", "message", "traceback"}) {
            if (!j.contains(key)) continue;
            const std::string text = j[key].is_string() ? j[key].get<std::string>() : j[key].dump();
            if (out.find(text) == std::string::npos) out += (out.empty() ? "" : ": ") + text;
        }
    }
    return out;
}

nlohmann::json askJson(const CdsAccess& access, const std::string& path, const std::string& dataset,
                       const std::string& post = {})
{
    constexpr long HTTP_ERRORS = 400, HTTP_UNAUTHORIZED = 401, HTTP_FORBIDDEN = 403, HTTP_OK = 200, HTTP_REDIRECT = 300;
    const Answer   a = ask(access, path, post);
    if (a.status >= HTTP_ERRORS) {
        std::string text = "Climate Data Store, HTTP " + std::to_string(a.status);
        if (const std::string reason = reasonIn(a); !reason.empty()) text += ": " + reason;
        if (a.status == HTTP_UNAUTHORIZED) text += ". Check the key in " + access.file;
        if (a.status == HTTP_FORBIDDEN) text += ". Accept the licence at the bottom of https://cds.climate.copernicus.eu/datasets/"
                                            + dataset + "?tab=download";
        throw IoException(text);
    }
    nlohmann::json j = nlohmann::json::parse(a.text, nullptr, false);
    if (a.status < HTTP_OK || a.status >= HTTP_REDIRECT || !j.is_object())
        throw IoException("Climate Data Store: unexpected answer, check url in " + access.file);
    return j;
}

std::string fetchResult(const std::string& url)
{
    std::string text;
    CurlHandle  h = makeHandle(url, STALL_TIMEOUT_S, {});
    curl_easy_setopt(h.get(), CURLOPT_NETRC, static_cast<long>(CURL_NETRC_IGNORED));
    curl_easy_setopt(h.get(), CURLOPT_WRITEFUNCTION, &writeToString);
    curl_easy_setopt(h.get(), CURLOPT_WRITEDATA, &text);
    const CURLcode rc = curl_easy_perform(h.get());
    if (rc != CURLE_OK) throw IoException("Climate Data Store: " + transferError(h.get(), rc));
    return text;
}

#endif // LOKI_GNSS_HAVE_CURL

} // namespace

CdsAccess readCdsAccess(const std::filesystem::path& file)
{
    std::ifstream in(file);
    if (!in.is_open()) throw IoException("Cannot open " + file.string());
    CdsAccess   out;
    std::string line;
    out.file = file.string();
    while (std::getline(in, line)) {
        if (line.rfind("\xEF\xBB\xBF", 0) == 0) line.erase(0, 3);      // byte order mark of Notepad
        const auto colon = line.find(':');
        if (colon == std::string::npos) continue;
        const std::string name = trimmed(line.substr(0, colon)), value = trimmed(line.substr(colon + 1));
        if (name == "url") out.url = value;
        if (name == "key") out.key = value;
    }
    while (!out.url.empty() && out.url.back() == '/') out.url.pop_back();
    if (out.url.empty() || out.key.empty())
        throw ParseException("The file " + out.file + " needs the lines 'url: ...' and 'key: ...' from "
                             "https://cds.climate.copernicus.eu/how-to-api");
    const bool local = out.url.rfind("http://127.0.0.1:", 0) == 0;      // tests
    if (out.url.rfind("https://", 0) != 0 && !local)
        throw ParseException("The address in " + out.file + " must start with https://");
    return out;
}

CdsAccess findCdsAccess()
{
    if (const std::string given = envOr("CDSAPI_RC"); !given.empty()) return readCdsAccess(given);
    std::error_code ec;
    for (const char* var : {"HOME", "USERPROFILE"}) {
        const std::string home = envOr(var);
        if (home.empty()) continue;
        const auto file = std::filesystem::path(home) / ".cdsapirc";
        if (std::filesystem::is_regular_file(file, ec)) return readCdsAccess(file);
    }
    return {};
}

std::string Era5Request::body() const
{
    const nlohmann::json j = {{"inputs",
        {{"variable", {"geopotential", "specific_humidity", "temperature"}},
         {"location", {{"latitude", onGrid(latDeg)}, {"longitude", onGrid(lonDeg)}}},
         {"date", nlohmann::json::array({isoDate(first) + "/" + isoDate(last)})},
         {"data_format", "csv"}}}};
    return j.dump();
}

std::string Era5Request::fileName() const
{
    std::string days = isoDate(first) + "_" + isoDate(last);
    std::erase(days, '-');
    return "ERA5_" + placePart(onGrid(latDeg), 'N', 'S', 4) + placePart(onGrid(lonDeg), 'E', 'W', 5) + "_" + days + ".csv";
}

CdsRequest Era5Request::request() const
{
    return {"reanalysis-era5-pressure-levels-timeseries", body(), ".csv"};
}

CdsRequest Era5AreaRequest::levels() const
{
    const Borders        b = bordersOf(*this);
    const nlohmann::json j = {{"inputs",
        {{"product_type", {"reanalysis"}},
         {"variable", {"geopotential", "specific_humidity", "temperature"}},
         {"date", nlohmann::json::array({isoDate(first) + "/" + isoDate(last)})},
         {"time", {"00:00", "03:00", "06:00", "09:00", "12:00", "15:00", "18:00", "21:00"}},
         {"pressure_level", {"50", "100", "150", "200", "250", "300", "400", "500", "600", "700", "850", "925", "1000"}},
         {"area", {b.north, b.west, b.south, b.east}},
         {"data_format", "grib"},
         {"download_format", "unarchived"}}}};
    return {"reanalysis-era5-pressure-levels", j.dump(), ".grib"};
}

CdsRequest Era5AreaRequest::terrain() const
{
    const Borders        b = bordersOf(*this);
    const nlohmann::json j = {{"inputs",
        {{"product_type", {"reanalysis"}},
         {"variable", {"geopotential"}},
         {"date", nlohmann::json::array({"2024-01-01/2024-01-01"})},
         {"time", {"00:00"}},
         {"area", {b.north, b.west, b.south, b.east}},
         {"data_format", "grib"},
         {"download_format", "unarchived"}}}};
    return {"reanalysis-era5-single-levels", j.dump(), ".grib"};
}

std::string Era5AreaRequest::levelsFileName() const
{
    std::string days = isoDate(first) + "_" + isoDate(last);
    std::erase(days, '-');
    return "ERA5_" + areaPart(*this) + "_" + days + ".grib";
}

std::string Era5AreaRequest::terrainFileName() const { return "ERA5_" + areaPart(*this) + "_terrain.grib"; }

#ifdef LOKI_GNSS_HAVE_CURL

void CdsClient::download(const CdsRequest& request, const std::filesystem::path& dest) const
{
    const auto text = [](const nlohmann::json& j, const char* key) {
        return j.contains(key) && j[key].is_string() ? j[key].get<std::string>() : std::string{};
    };
    const std::string job = text(askJson(m_access, "processes/" + request.dataset + "/execution", request.dataset, request.body), "jobID");
    if (job.empty()) throw IoException("Climate Data Store: the request got no number.");
    LOKI_INFO("Climate Data Store: request " + job + " is in the queue.");

    // The state is asked for more and more rarely, as the official client does it.
    constexpr double FIRST_WAIT_S = 1.0, GROWTH = 1.5, LONGEST_WAIT_S = 30.0, GIVE_UP_S = 1200.0;
    double           wait = FIRST_WAIT_S, waited = 0.0;
    for (;;) {
        const std::string state = text(askJson(m_access, "jobs/" + job, request.dataset), "status");
        if (state == "successful") break;
        if (state != "accepted" && state != "running") {
            std::string reason;
            // The reason of a failure is in the results, which are an error too.
            if (state == "failed" || state == "rejected") reason = reasonIn(ask(m_access, "jobs/" + job + "/results", {}));
            throw IoException("Climate Data Store: the request is " + (state.empty() ? "in an unknown state" : state)
                              + (reason.empty() ? "" : ": " + reason)
                              + ". The newest days are published after about 5 days.");
        }
        if (waited > GIVE_UP_S)
            throw IoException("Climate Data Store: the request still waits after 20 minutes. Run --download later.");
        std::this_thread::sleep_for(std::chrono::duration<double>(wait));
        waited += wait;
        wait = std::min(GROWTH * wait, LONGEST_WAIT_S);
    }
    const nlohmann::json results = askJson(m_access, "jobs/" + job + "/results", request.dataset);
    const nlohmann::json asset   = results.value("asset", nlohmann::json::object()).value("value", nlohmann::json::object());
    const std::string    url     = text(asset, "href");
    if (url.empty()) throw IoException("Climate Data Store: the answer has no file.");

    std::string content = fetchResult(url);
    if (content.rfind("PK", 0) == 0) {
        auto files = readZip(content);
        std::erase_if(files, [&request](const auto& f) { return !f.first.ends_with(request.extension); });
        if (files.size() != 1)
            throw IoException("Climate Data Store: expected one file " + request.extension + ", got " + std::to_string(files.size()));
        content = std::move(files.front().second);
    }
    std::error_code ec;
    std::filesystem::create_directories(dest.parent_path(), ec);
    const std::filesystem::path part = dest.string() + ".part";
    {
        std::ofstream out(part, std::ios::binary | std::ios::trunc);
        out << content;
        if (!out.good()) throw IoException("Cannot write " + part.string());
    }
    std::filesystem::remove(dest, ec);
    std::filesystem::rename(part, dest, ec);
    if (ec) throw IoException("Cannot write " + dest.string());
}

#else

void CdsClient::download(const CdsRequest& /*request*/, const std::filesystem::path& /*dest*/) const
{
    throw IoException("loki_gnss was built without libcurl, ERA5 cannot be downloaded.");
}

#endif // LOKI_GNSS_HAVE_CURL

} // namespace loki::gnss
