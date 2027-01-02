#include <loki/gnss/ionexFile.hpp>

#include <loki/core/exceptions.hpp>
#include <loki/gnss/gnssUtils.hpp>
#include <loki/gnss/gzipReader.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <fstream>
#include <iomanip>
#include <limits>
#include <sstream>

using namespace loki;

namespace loki::gnss {

namespace {

constexpr double      NONE         = std::numeric_limits<double>::quiet_NaN();
constexpr int         NO_VALUE     = 9999;
constexpr std::size_t LABEL_COLUMN = 60, VALUE_WIDTH = 5, VALUES_PER_LINE = 16;
constexpr double      SAME_TIME_S  = 1.0, FULL_TURN_DEG = 360.0, DAY_S = 86400.0;
constexpr double      GRID_TOLERANCE_DEG = 1.0e-6;

std::string trimmed(const std::string& s)
{
    const auto a = s.find_first_not_of(' ');
    return a == std::string::npos ? std::string{} : s.substr(a, s.find_last_not_of(' ') - a + 1);
}

/// Lines of the file with the place for messages.
class Lines {
public:
    explicit Lines(const std::string& path) : m_path(path), m_stream(readGzipText(path)) {}
    bool next()
    {
        ++m_number;
        return static_cast<bool>(std::getline(m_stream, m_line));
    }
    [[nodiscard]] std::string label() const
    {
        return m_line.size() > LABEL_COLUMN ? trimmed(m_line.substr(LABEL_COLUMN)) : std::string{};
    }
    [[nodiscard]] std::string field(std::size_t start, std::size_t width) const
    {
        return start < m_line.size() ? trimmed(m_line.substr(start, width)) : std::string{};
    }
    [[nodiscard]] double number(std::size_t start, std::size_t width) const
    {
        const std::string text = field(start, width);
        try {
            std::size_t  used  = 0;
            const double value = std::stod(text, &used);
            if (used == text.size()) return value;
        } catch (const std::exception&) {
            // reported below with the place
        }
        fail("'" + text + "' is not a number");
    }
    [[noreturn]] void fail(const std::string& what) const
    {
        throw ParseException("IONEX file " + m_path + ", line " + std::to_string(m_number) + ": " + what + ".");
    }

private:
    std::string        m_path;
    std::istringstream m_stream;
    std::string        m_line;
    std::size_t        m_number{0};
};

/// Points from first to last; the three numbers are in columns of 6 characters.
std::vector<double> axis(const Lines& in, double first, double last, double step)
{
    if (step == 0.0 || (last - first) / step < 0.0) in.fail("wrong grid");
    const auto          n = static_cast<std::size_t>(std::llround((last - first) / step)) + 1;
    std::vector<double> out(n);
    for (std::size_t i = 0; i < n; ++i) out[i] = first + static_cast<double>(i) * step;
    return out;
}

/// One map up to its end; the line with its start was read.
TecMap readMap(Lines& in, int exponent, const std::string& end)
{
    TecMap map;
    map.exponent = exponent;
    bool hasTime = false;
    while (in.next()) {
        const std::string label = in.label();
        if (label == end) {
            if (!hasTime || map.tec.size() < 2) in.fail("the map has no time or fewer than two latitudes");
            return map;
        }
        if (label == "EPOCH OF CURRENT MAP") {
            const auto part = [&in](std::size_t i) { return static_cast<int>(in.number(6 * i, 6)); };
            map.time = gpsTimeFromCalendar(part(0), part(1), part(2), 0, 0, 0.0);
            map.time = shiftTime(map.time, 3600.0 * part(3) + 60.0 * part(4) + part(5));
            hasTime  = true;
        } else if (label == "EXPONENT") {
            map.exponent = static_cast<int>(in.number(0, 6));
        } else if (label == "LAT/LON1/LON2/DLON/H") {
            const auto lons = axis(in, in.number(8, 6), in.number(14, 6), in.number(20, 6));
            if (map.lons.empty()) map.lons = lons;
            if (lons.size() != map.lons.size() || lons.size() < 2) in.fail("rows of the map have different lengths");
            map.lats.push_back(in.number(2, 6));
            auto&        row   = map.tec.emplace_back();
            const double scale = std::pow(10.0, map.exponent);
            while (row.size() < lons.size()) {
                if (!in.next()) in.fail("the map is not complete");
                for (std::size_t k = 0; k < VALUES_PER_LINE && row.size() < lons.size(); ++k) {
                    const double raw = in.number(k * VALUE_WIDTH, VALUE_WIDTH);
                    row.push_back(raw == NO_VALUE ? NONE : raw * scale);
                }
            }
        }
    }
    in.fail("the map has no end");
}

/// Bilinear value of one map, NaN outside its latitudes.
double valueAt(const TecMap& m, double lat, double lon)
{
    const double step = m.lats[1] - m.lats[0], lonStep = m.lons[1] - m.lons[0];
    const double row  = (lat - m.lats[0]) / step;
    const double last = static_cast<double>(m.lats.size() - 1);
    // The outermost row is 2.5 deg from the pole, over it the nearest row is used.
    const double r = std::clamp(row, 0.0, last);
    if (std::abs(r - row) > 1.0 + GRID_TOLERANCE_DEG) return NONE;
    double east = std::fmod(lon - m.lons[0], FULL_TURN_DEG);
    if (east < 0.0) east += FULL_TURN_DEG;
    const double column = east / lonStep;
    const auto   i = std::min(static_cast<std::size_t>(r), m.lats.size() - 2);
    const auto   j = static_cast<std::size_t>(column);
    if (j >= m.lons.size() || (j + 1 == m.lons.size() && column > static_cast<double>(j))) return NONE;
    const std::size_t k = std::min(j + 1, m.lons.size() - 1);
    const double      p = r - static_cast<double>(i), q = column - static_cast<double>(j);
    return (1.0 - p) * ((1.0 - q) * m.tec[i][j] + q * m.tec[i][k])
         + p * ((1.0 - q) * m.tec[i + 1][j] + q * m.tec[i + 1][k]);
}

} // namespace

IonexFile readIonex(const std::string& path)
{
    Lines     in(path);
    IonexFile out;
    if (!in.next() || in.label() != "IONEX VERSION / TYPE") in.fail("this is not an IONEX file");
    out.version  = in.field(0, 8);
    int exponent = -1;
    while (true) {
        if (!in.next()) in.fail("the header has no end");
        const std::string label = in.label();
        if (label == "END OF HEADER") break;
        if (label == "MAPPING FUNCTION") out.mappingFunction = in.field(2, 4);
        else if (label == "BASE RADIUS") out.baseRadius = in.number(0, 8);
        else if (label == "EXPONENT") exponent = static_cast<int>(in.number(0, 6));
        else if (label == "HGT1 / HGT2 / DHGT") {
            out.mapHeight = in.number(2, 6);
            if (out.mapHeight != in.number(8, 6)) in.fail("maps of more layers are not supported");
        } else if (label == "STATION / BIAS / RMS") {
            const std::string letter = in.field(3, 1);
            out.stationBiasNs[(letter.empty() ? "G" : letter) + in.field(6, 4)] = in.number(26, 10);
        }
    }
    while (in.next()) {
        const std::string label = in.label();
        if (label == "START OF TEC MAP") out.tecMaps.push_back(readMap(in, exponent, "END OF TEC MAP"));
        else if (label == "START OF RMS MAP") out.rmsMaps.push_back(readMap(in, exponent, "END OF RMS MAP"));
        else if (label == "END OF FILE") break;
    }
    if (out.tecMaps.empty()) in.fail("there is no map");
    const auto older = [](const TecMap& a, const TecMap& b) { return a.time.totalSeconds() < b.time.totalSeconds(); };
    std::stable_sort(out.tecMaps.begin(), out.tecMaps.end(), older);
    std::stable_sort(out.rmsMaps.begin(), out.rmsMaps.end(), older);
    return out;
}

void appendIonex(IonexFile& file, const IonexFile& next)
{
    if (file.mapHeight != next.mapHeight || file.baseRadius != next.baseRadius)
        throw DataException("IONEX files of two days have different layers.");
    const auto add = [](std::vector<TecMap>& to, const std::vector<TecMap>& from) {
        for (const auto& m : from)
            if (to.empty() || m.time.totalSeconds() > to.back().time.totalSeconds() + SAME_TIME_S) to.push_back(m);
    };
    add(file.tecMaps, next.tecMaps);
    add(file.rmsMaps, next.rmsMaps);
}

double ionexVtec(const IonexFile& file, const GpsTime& t, double latDeg, double lonDeg)
{
    const auto&  maps = file.tecMaps;
    const double s    = t.totalSeconds();
    if (maps.empty() || s < maps.front().time.totalSeconds() - SAME_TIME_S
        || s > maps.back().time.totalSeconds() + SAME_TIME_S)
        return NONE;
    // A map stays under the Sun: at another time the same values are farther to the west or east.
    const auto turned = [&](const TecMap& m) {
        return valueAt(m, latDeg, lonDeg + (s - m.time.totalSeconds()) * FULL_TURN_DEG / DAY_S);
    };
    const auto after = std::find_if(maps.begin(), maps.end(),
                                    [s](const TecMap& m) { return m.time.totalSeconds() >= s; });
    if (after == maps.begin()) return turned(maps.front());
    if (after == maps.end()) return turned(maps.back());
    const TecMap& a = *(after - 1);
    const double  f = (s - a.time.totalSeconds()) / (after->time.totalSeconds() - a.time.totalSeconds());
    return f >= 1.0 ? turned(*after) : (1.0 - f) * turned(a) + f * turned(*after);
}

void writeIonex(const IonexFile& file, const std::string& path, const std::vector<std::string>& comment)
{
    const auto& maps = file.tecMaps;
    if (maps.empty()) throw DataException("There is no map for the IONEX file.");
    const auto& lats = maps.front().lats;
    const auto& lons = maps.front().lons;
    if (lats.size() < 2 || lons.size() < 2) throw DataException("A map for the IONEX file needs at least 2 x 2 points.");
    for (const auto* list : {&file.tecMaps, &file.rmsMaps})
        for (const auto& m : *list)
            if (m.lats != lats || m.lons != lons || m.tec.size() != lats.size())
                throw DataException("All maps of an IONEX file must have the same grid.");

    std::ostringstream out;
    const auto         line = [&out](const std::string& text, const std::string& label) {
        out << std::left << std::setw(static_cast<int>(LABEL_COLUMN)) << text.substr(0, LABEL_COLUMN) << label << "\n";
    };
    const auto whole = [](long long v, int width) {
        std::ostringstream o;
        o << std::setw(width) << v;
        return o.str();
    };
    const auto decimal = [](double v, int width) {
        std::ostringstream o;
        o << std::fixed << std::setprecision(1) << std::setw(width) << v;
        return o.str();
    };
    const auto epoch = [&whole](const GpsTime& t) {
        using namespace std::chrono;
        const auto           s    = static_cast<long long>(std::llround(t.totalSeconds()));
        const long long      rest = s % 86400;
        const year_month_day date{sys_days{year{1980} / January / 6} + days{s / 86400}};
        return whole(static_cast<int>(date.year()), 6) + whole(static_cast<unsigned>(date.month()), 6)
             + whole(static_cast<unsigned>(date.day()), 6) + whole(rest / 3600, 6) + whole(rest / 60 % 60, 6)
             + whole(rest % 60, 6);
    };
    constexpr int EXPONENT = -1;
    line(decimal(1.0, 8) + std::string(12, ' ') + "IONOSPHERE MAPS     GNSS", "IONEX VERSION / TYPE");
    for (const auto& c : comment) line(c, "COMMENT");
    line(epoch(maps.front().time), "EPOCH OF FIRST MAP");
    line(epoch(maps.back().time), "EPOCH OF LAST MAP");
    const double span = maps.back().time.totalSeconds() - maps.front().time.totalSeconds();
    const double step = maps.size() > 1 ? span / static_cast<double>(maps.size() - 1) : 0.0;
    // 0 = the maps have different distances in time.
    bool even = true;
    for (std::size_t i = 1; i < maps.size(); ++i)
        even = even && std::abs(maps[i].time.totalSeconds() - maps[i - 1].time.totalSeconds() - step) < SAME_TIME_S;
    line(whole(even ? std::llround(step) : 0, 6), "INTERVAL");
    line(whole(static_cast<long long>(maps.size()), 6), "# OF MAPS IN FILE");
    line("  " + file.mappingFunction, "MAPPING FUNCTION");
    line(decimal(file.baseRadius, 8), "BASE RADIUS");
    line(whole(2, 6), "MAP DIMENSION");
    const auto three = [&decimal](double a, double b, double c) { return "  " + decimal(a, 6) + decimal(b, 6) + decimal(c, 6); };
    line(three(file.mapHeight, file.mapHeight, 0.0), "HGT1 / HGT2 / DHGT");
    line(three(lats.front(), lats.back(), lats[1] - lats[0]), "LAT1 / LAT2 / DLAT");
    line(three(lons.front(), lons.back(), lons[1] - lons[0]), "LON1 / LON2 / DLON");
    line(whole(EXPONENT, 6), "EXPONENT");
    line("", "END OF HEADER");
    const auto write = [&](const std::vector<TecMap>& list, const std::string& kind) {
        for (std::size_t n = 0; n < list.size(); ++n) {
            const TecMap&     m      = list[n];
            const std::string number = whole(static_cast<long long>(n + 1), 6);
            line(number, "START OF " + kind + " MAP");
            line(epoch(m.time), "EPOCH OF CURRENT MAP");
            for (std::size_t i = 0; i < lats.size(); ++i) {
                line("  " + decimal(lats[i], 6) + decimal(lons.front(), 6) + decimal(lons.back(), 6)
                         + decimal(lons[1] - lons[0], 6) + decimal(file.mapHeight, 6), "LAT/LON1/LON2/DLON/H");
                for (std::size_t j = 0; j < lons.size(); ++j) {
                    const double v = m.tec[i][j];
                    out << whole(std::isfinite(v) ? std::llround(v * std::pow(10.0, -EXPONENT)) : NO_VALUE,
                                 static_cast<int>(VALUE_WIDTH));
                    if ((j + 1) % VALUES_PER_LINE == 0 || j + 1 == lons.size()) out << "\n";
                }
            }
            line(number, "END OF " + kind + " MAP");
        }
    };
    write(file.tecMaps, "TEC");
    write(file.rmsMaps, "RMS");
    line("", "END OF FILE");

    std::ofstream target(path, std::ios::binary);
    target << out.str();
    target.close();
    if (!target) throw IoException("Cannot write " + path);
}

} // namespace loki::gnss
