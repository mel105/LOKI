#include <loki/gnss/troposphereFile.hpp>

#include <loki/core/exceptions.hpp>
#include <loki/gnss/gnssProductCatalog.hpp>
#include <loki/gnss/gzipReader.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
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
            // " TROPO PARAMETER NAMES  TROTOT STDDEV ..."; some centres write PARAMETERS.
            std::string a, b, c;
            if (words >> a >> b >> c && a == "TROPO" && b.rfind("PARAMETER", 0) == 0 && c.rfind("NAMES", 0) == 0)
                for (std::string name; words >> name;) names.push_back(name);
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
        TropoReferenceEpoch e;
        e.time = epochOf(time, file.string());
        double value = 0.0;
        for (std::size_t i = 0; i < names.size() && words >> value; ++i) {
            constexpr double MM = 1.0e-3;
            if (names[i] == "TROTOT") e.ztdM = MM * value;
            else if (names[i] == "TGNTOT") e.gradientNorthM = MM * value;
            else if (names[i] == "TGETOT") e.gradientEastM = MM * value;
            else if (names[i] == "IWV") e.iwvKgM2 = value;
            else if (names[i] == "WMTEMP") e.meanTempK = value;
        }
        if (std::isfinite(e.ztdM)) out.epochs.push_back(e);
    }
    if (!any) throw ParseException("No block TROP/SOLUTION in " + file.string());
    std::sort(out.epochs.begin(), out.epochs.end(), [](const auto& x, const auto& y) {
        return x.time.totalSeconds() < y.time.totalSeconds();
    });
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
