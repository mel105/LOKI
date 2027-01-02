#include <loki/gnss/troposphereFile.hpp>

#include <loki/core/exceptions.hpp>
#include <loki/core/logger.hpp>
#include <loki/gnss/gnssProductCatalog.hpp>
#include <loki/gnss/gzipReader.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <map>
#include <sstream>

using namespace loki;

namespace loki::gnss {

namespace {

constexpr std::size_t SHORT_NAME = 4;

std::string shortName(const std::string& name)
{
    std::string s = name.substr(0, SHORT_NAME);
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
    return s;
}

/// "2024:075:01800", in old versions "24:075:01800".
GpsTime epochOf(const std::string& text, const std::string& where)
{
    std::istringstream in(text);
    int                year = 0, doy = 0;
    double             seconds = 0.0;
    char               a = 0, b = 0;
    if (!(in >> year >> a >> doy >> b >> seconds) || a != ':' || b != ':')
        throw ParseException("Wrong time '" + text + "' in " + where);
    constexpr int SHORT_YEARS = 100, CENTURY_LIMIT = 80;
    if (year < SHORT_YEARS) year += year < CENTURY_LIMIT ? 2000 : 1900;
    const ProductDate date = ProductDate::fromYearDoy(year, doy);
    return {date.gpsWeek, 86400.0 * date.gpsDow + seconds};
}

/// Names of the columns from " TROPO PARAMETER NAMES  TROTOT STDDEV ..."; some centres write PARAMETERS.
bool takeNames(const std::string& line, std::vector<std::string>& names)
{
    std::istringstream words(line);
    std::string        a, b, c;
    if (!(words >> a >> b >> c) || a != "TROPO" || b.rfind("PARAMETER", 0) != 0 || c.rfind("NAMES", 0) != 0) return false;
    for (std::string name; words >> name;) names.push_back(name);
    return true;
}

TropoReferenceEpoch readEpoch(std::istringstream& words, const std::vector<std::string>& names, const GpsTime& time)
{
    TropoReferenceEpoch e;
    e.time = time;
    double value = 0.0;
    for (std::size_t i = 0; i < names.size() && words >> value; ++i) {
        constexpr double MM = 1.0e-3;
        if (names[i] == "TROTOT") e.ztdM = MM * value;
        else if (names[i] == "TGNTOT") e.gradientNorthM = MM * value;
        else if (names[i] == "TGETOT") e.gradientEastM = MM * value;
        else if (names[i] == "IWV") e.iwvKgM2 = value;
        else if (names[i] == "WMTEMP") e.meanTempK = value;
    }
    return e;
}

} // namespace

TropoReference readTropoReference(const std::filesystem::path& file, const std::vector<std::string>& stations)
{
    TropoReference out;
    out.file     = file.string();
    // "EUR0OPSFIN_20240700000_07D_01H_TRO.TRO.gz" -> "EUR0OPSFIN", other names without the extension.
    constexpr std::size_t CENTRE_LENGTH = 10;
    out.solution = file.filename().string();
    const auto mark = out.solution.find_first_of("_.");
    out.solution = out.solution.substr(0, mark == CENTRE_LENGTH ? mark : out.solution.find('.'));
    std::vector<std::string> wanted;
    for (const auto& s : stations)
        if (s.size() >= SHORT_NAME) wanted.push_back(shortName(s));

    std::istringstream       in(readGzipText(file.string()));
    std::vector<std::string> names;
    std::string              line;
    bool                     solution = false, any = false;
    if (!std::getline(in, line) || line.rfind("%=TRO", 0) != 0)
        throw ParseException("Not a troposphere file SINEX_TRO: " + file.string());
    while (std::getline(in, line)) {
        if (line.rfind("+TROP/SOLUTION", 0) == 0) { solution = any = true; continue; }
        if (line.rfind("-TROP/SOLUTION", 0) == 0) { solution = false; continue; }
        if (line.empty() || line.front() == '-' || line.front() == '+') continue;
        std::istringstream words(line);
        if (!solution) {
            takeNames(line, names);
            continue;
        }
        if (line.front() == '*') continue;
        std::string station, time;
        words >> station >> time;
        const std::string name = shortName(station);
        if (std::find(wanted.begin(), wanted.end(), name) == wanted.end()) continue;
        if (!out.station.empty() && station != out.station) continue;
        if (names.empty()) throw ParseException("No TROPO PARAMETER NAMES in " + file.string());
        out.station = station;
        const TropoReferenceEpoch e = readEpoch(words, names, epochOf(time, file.string()));
        if (std::isfinite(e.ztdM)) out.epochs.push_back(e);
    }
    if (!any) throw ParseException("No block TROP/SOLUTION in " + file.string());
    std::sort(out.epochs.begin(), out.epochs.end(), [](const auto& x, const auto& y) {
        return x.time.totalSeconds() < y.time.totalSeconds();
    });
    return out;
}

std::vector<TropoStation> readTropoNetwork(const std::filesystem::path& file)
{
    std::istringstream                 in(readGzipText(file.string()));
    std::string                        line;
    std::vector<std::string>           names;
    std::vector<TropoStation>          out;
    std::map<std::string, std::size_t> index;
    enum class Block { NONE, SITES, SOLUTION } block = Block::NONE;
    if (!std::getline(in, line) || line.rfind("%=TRO", 0) != 0)
        throw ParseException("Not a troposphere file SINEX_TRO: " + file.string());
    while (std::getline(in, line)) {
        if (line.rfind("+SITE/ID", 0) == 0) { block = Block::SITES; continue; }
        if (line.rfind("+TROP/SOLUTION", 0) == 0) { block = Block::SOLUTION; continue; }
        if (line.empty() || line.front() == '*' || line.front() == '+') continue;
        if (line.front() == '-') { block = Block::NONE; continue; }
        std::istringstream words(line);
        std::string        name;
        if (block == Block::NONE) {
            takeNames(line, names);
        } else if (block == Block::SITES) {
            // Name, point, DOMES, technique and a description with spaces; then longitude, latitude and heights.
            constexpr std::size_t NUMBERS = 48;
            TropoStation          s;
            if (!(words >> s.name) || line.size() <= NUMBERS) continue;
            std::istringstream place(line.substr(NUMBERS));
            if (!(place >> s.lonDeg >> s.latDeg >> s.heightM)) {
                LOKI_WARNING("The station " + s.name + " has a wrong position in " + file.string() + " and is not used.");
                continue;
            }
            if (s.lonDeg > 180.0) s.lonDeg -= 360.0;
            // EUREF calls the last column GEOID_HGT, but it is the height over the sea level as in the files of CODE.
            if (double sea = 0.0; place >> sea) s.seaLevelM = sea;
            index.emplace(s.name, out.size());
            out.push_back(std::move(s));
        } else {
            std::string time;
            words >> name >> time;
            const auto found = index.find(name);
            if (found == index.end()) continue;     // files of EUREF have a few stations without a position
            const TropoReferenceEpoch e = readEpoch(words, names, epochOf(time, file.string()));
            if (std::isfinite(e.ztdM)) out[found->second].epochs.push_back(e);
        }
    }
    if (out.empty() || names.empty()) throw ParseException("No positions of stations or no names of parameters in " + file.string()
                                                            + ". The file must have the version 2.00.");
    for (auto& s : out)
        std::sort(s.epochs.begin(), s.epochs.end(),
                  [](const auto& x, const auto& y) { return x.time.totalSeconds() < y.time.totalSeconds(); });
    return out;
}

TropoReferenceEpoch TropoReference::at(const GpsTime& time, double maxGapS) const
{
    constexpr double    SAME_S = 0.5;
    const double        t      = time.totalSeconds();
    TropoReferenceEpoch out;
    out.time = time;
    const auto after = std::find_if(epochs.begin(), epochs.end(),
                                    [&](const auto& e) { return e.time.totalSeconds() >= t - SAME_S; });
    if (after == epochs.end()) return out;
    if (std::abs(after->time.totalSeconds() - t) <= SAME_S) return *after;
    if (after == epochs.begin()) return out;
    const auto&  a = *(after - 1);
    const auto&  b = *after;
    const double t0 = a.time.totalSeconds(), span = b.time.totalSeconds() - t0, w = (t - t0) / span;
    if (span > maxGapS + SAME_S) return out;
    const auto between = [w](double x, double y) { return x + w * (y - x); };
    out.ztdM           = between(a.ztdM, b.ztdM);
    out.gradientNorthM = between(a.gradientNorthM, b.gradientNorthM);
    out.gradientEastM  = between(a.gradientEastM, b.gradientEastM);
    out.iwvKgM2        = between(a.iwvKgM2, b.iwvKgM2);
    out.meanTempK      = between(a.meanTempK, b.meanTempK);
    return out;
}

} // namespace loki::gnss
