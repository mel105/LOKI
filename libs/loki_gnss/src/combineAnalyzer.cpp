#include <loki/gnss/combineAnalyzer.hpp>

#include "csvRows.hpp"
#include "qcFormat.hpp"

#include <loki/gnss/gnssProductCatalog.hpp>
#include <loki/io/csvTable.hpp>

#include <algorithm>
#include <cmath>
#include <limits>

using namespace loki;

namespace loki::gnss {

using qcreport::fixed;
using qcreport::mjdGps;
using qcreport::numbers;
using qcreport::texts;
using qcreport::timeText;

namespace {

constexpr double MM = 1000.0;

/// Mean and standard deviation of differences; NaN values are left out.
struct Spread {
    double sum{0.0}, squares{0.0}, count{0.0};

    void add(double d)
    {
        if (!std::isfinite(d)) return;
        sum += d;
        squares += d * d;
        count += 1.0;
    }
    [[nodiscard]] double mean() const { return count > 0.0 ? sum / count : std::numeric_limits<double>::quiet_NaN(); }
    [[nodiscard]] double deviation() const
    {
        return count > 0.0 ? std::sqrt(std::max(0.0, squares / count - mean() * mean())) : std::numeric_limits<double>::quiet_NaN();
    }
};

Spread atStation(const std::vector<std::vector<double>>& ztd, const TropoCombiner& c, std::size_t station)
{
    Spread out;
    for (std::size_t t = 0; t < c.times().size(); ++t) out.add(ztd[station][t] - c.stations()[station].ztdM[t]);
    return out;
}

Spread atTime(const std::vector<std::vector<double>>& ztd, const TropoCombiner& c, std::size_t time)
{
    Spread out;
    for (std::size_t s = 0; s < c.stations().size(); ++s)
        if (c.stations()[s].used) out.add(ztd[s][time] - c.stations()[s].ztdM[time]);
    return out;
}

std::vector<CombinePoint> readPoints(const std::string& file, const TropoCombiner& c, const WeatherGrid& model)
{
    csvrows::CsvRows rows(file);
    const auto name = rows.column({"name", "point", "station"}), lat = rows.column({"lat_deg", "lat", "latitude"});
    const auto lon = rows.column({"lon_deg", "lon", "longitude"}), height = rows.column({"height_m", "height", "h"});
    if (lat < 0 || lon < 0 || height < 0)
        throw ParseException("The file of points " + file + " needs the columns name, lat_deg, lon_deg and height_m.");
    std::vector<CombinePoint> out;
    while (rows.next()) {
        const double b = rows.number(lat), l = rows.number(lon), h = rows.number(height);
        if (!std::isfinite(b) || !std::isfinite(l) || !std::isfinite(h)) throw ParseException("A number is missing" + rows.where());
        const std::string given = rows.text(name), label = given.empty() ? "P" + std::to_string(out.size() + 1) : given;
        if (!model.covers(b, l)) {
            LOKI_WARNING("The point " + label + " is outside of the weather model and is left out.");
            continue;
        }
        out.push_back({label, c.weather(b, l, h)});
    }
    if (out.empty()) throw DataException("No point of " + file + " is in the area.");
    return out;
}

} // namespace

std::filesystem::path CombineAnalyzer::_path(const std::string& table) const
{
    const auto d = ProductDate::fromYearDoy(m_cfg.gnss.year, m_cfg.gnss.doy);
    const auto two = [](int v) { return (v < 10 ? "0" : "") + std::to_string(v); };
    return m_cfg.csvDir / ("tropo_combine_" + std::to_string(d.year) + two(d.month) + two(d.day) + "_" + table + ".csv");
}

CombineFindings CombineAnalyzer::run() const
{
    const TropoCombineConfig& cfg = m_cfg.tropo.combine;
    CombineFindings           f;
    f.variant = combineVariantFromString(cfg.variant);

    const WeatherGrid model(cfg.era5File, cfg.terrainFile);
    LOKI_INFO("Weather model: " + std::to_string(model.times().size()) + " times, " + fixed(model.southDeg(), 2) + " to "
              + fixed(model.northDeg(), 2) + " deg north, " + fixed(model.westDeg(), 2) + " to " + fixed(model.eastDeg(), 2)
              + " deg east");
    auto stations = readTropoNetwork(cfg.networkFile);
    std::erase_if(stations, [&](const TropoStation& s) {
        // "GOPE" leaves out GOPE00CZE too.
        const bool unwanted = std::any_of(cfg.exclude.begin(), cfg.exclude.end(), [&](const std::string& e) {
            return !e.empty() && s.name.rfind(e, 0) == 0;
        });
        return unwanted || !model.covers(s.latDeg, s.lonDeg);
    });
    f.changedHeights = correctSeaLevels(stations, Gpt3::fromGrids());

    const auto   date = ProductDate::fromYearDoy(m_cfg.gnss.year, m_cfg.gnss.doy);
    constexpr double DAY_S = 86400.0;
    const GpsTime    first{date.gpsWeek, DAY_S * date.gpsDow}, last{date.gpsWeek, DAY_S * (date.gpsDow + 1)};
    const TropoCombiner combiner(stations, model, first, last);
    std::size_t         used = 0;
    for (const auto& s : combiner.stations()) {
        if (s.used) ++used;
        else LOKI_WARNING("The station " + s.name + " disagrees with its surroundings and was left out.");
    }
    LOKI_INFO("Stations: " + std::to_string(used) + ", times: " + std::to_string(combiner.times().size()));

    for (const int groups : {0, 3, 2})
        for (const auto& c : combiner.check(groups)) f.checks.push_back(c);
    auto delays = combiner.withoutStations(0, {f.variant, CombineVariant::MODEL});
    f.without   = std::move(delays[0]);
    f.model     = std::move(delays[1]);
    for (const auto& c : f.checks)
        if (c.variant == f.variant || c.variant == CombineVariant::MODEL)
            LOKI_INFO("Without " + c.group + ", " + combineVariantLetter(c.variant) + " (" + combineVariantName(c.variant)
                      + ") minus GNSS: mean " + fixed(MM * c.meanM, 1) + " mm, std " + fixed(MM * c.stdM, 1) + " mm");
    if (!cfg.pointsFile.empty()) f.points = readPoints(cfg.pointsFile, combiner, model);

    _writeProtocol(combiner, f, !cfg.terrainFile.empty());
    _writeTables(combiner, f);
    _writeMap(combiner, f, model);
    return f;
}

void CombineAnalyzer::_writeProtocol(const TropoCombiner& c, const CombineFindings& f, bool terrain) const
{
    const TropoCombineConfig& cfg = m_cfg.tropo.combine;
    const std::string         name = _path("protocol").stem().string() + ".txt";
    qcreport::TextReport      p(m_cfg.protocolsDir / name, "LOKI TROPOSPHERE OVER AN AREA: GNSS AND WEATHER MODEL");

    // -- Inputs ---------------------------------------------------------------------
    p.fact("Network of stations", cfg.networkFile);
    p.fact("Weather model", cfg.era5File);
    p.fact("Heights of the map", cfg.mapHeightM ? fixed(*cfg.mapHeightM, 0) + " m over the sea level"
                                 : terrain ? "terrain of ERA5, " + cfg.terrainFile : "sea level, the terrain is not known");
    p.fact("Area", fixed(cfg.southDeg, 2) + " to " + fixed(cfg.northDeg, 2) + " deg north, " + fixed(cfg.westDeg, 2) + " to "
                       + fixed(cfg.eastDeg, 2) + " deg east");
    p.fact("Times", std::to_string(c.times().size()) + ", " + timeText(c.times().front()) + " to " + timeText(c.times().back())
                        + " GPS time");
    p.fact("Variant", std::string(1, combineVariantLetter(f.variant)) + ", " + combineVariantName(f.variant));
    p.fact("Range of variogram", fixed(c.rangeKm(f.variant), 0) + " km");
    p.line("");
    p.line("ZHD = hydrostatic delay from the weather model, ZWD = ZTD - ZHD at the stations, interpolated at the sea level.");

    // -- Check ----------------------------------------------------------------------
    p.section("ACCURACY AT PLACES THAT WERE LEFT OUT, ZTD MINUS GNSS");
    p.line("Stations closer than 10 km are one place and are left out together.");
    p.line("");
    const std::vector<int> widths{13, 4, 32, 9, 11, 11};
    p.row(widths, {"Left out", "", "Variant", "Values", "Mean [mm]", "Std [mm]", "RMS [mm]"});
    for (std::size_t i = 0; i < f.checks.size(); ++i) {
        const auto& k = f.checks[i];
        if (i > 0 && f.checks[i - 1].group != k.group) p.line("");
        p.row(widths, {k.group, (k.variant == f.variant ? "> " : "  ") + std::string(1, combineVariantLetter(k.variant)),
                       combineVariantName(k.variant), std::to_string(k.count), fixed(MM * k.meanM, 1), fixed(MM * k.stdM, 1),
                       fixed(MM * k.rmsM, 1)});
    }

    // -- Stations -------------------------------------------------------------------
    p.section("STATIONS, EACH COMPUTED WITHOUT ITS PLACE");
    p.line("Height over the sea level. Differences: the chosen variant and the weather model alone, both minus GNSS.");
    p.line("");
    const std::vector<int> wide{12, 10, 10, 10, 11, 10, 12, 10};
    p.row(wide, {"Station", "Latitude", "Longitude", "Height", "Combined", "+- std", "Model", "+- std", ""});
    p.row(wide, {"", "[deg]", "[deg]", "[m]", "[mm]", "[mm]", "[mm]", "[mm]", ""});
    for (std::size_t s = 0; s < c.stations().size(); ++s) {
        const auto& x = c.stations()[s];
        const auto  a = atStation(f.without, c, s), b = atStation(f.model, c, s);
        std::string note;
        if (!x.used) note = "left out, it disagrees with its surroundings";
        else if (std::find(f.changedHeights.begin(), f.changedHeights.end(), x.name) != f.changedHeights.end())
            note = "height from the geoid, the one in the file is wrong or missing";
        p.row(wide, {x.name, fixed(x.weather.latDeg, 4), fixed(x.weather.lonDeg, 4), fixed(x.weather.seaLevelM, 1),
                     fixed(MM * a.mean(), 1), fixed(MM * a.deviation(), 1), fixed(MM * b.mean(), 1), fixed(MM * b.deviation(), 1),
                     note});
    }

    // -- Points ---------------------------------------------------------------------
    for (const auto& point : f.points) {
        p.section("POINT " + point.name + ", " + fixed(point.weather.latDeg, 5) + " deg, " + fixed(point.weather.lonDeg, 5)
                  + " deg, " + fixed(point.weather.seaLevelM, 1) + " m over the sea level");
        const std::vector<int> columns{20, 10, 10, 10, 9, 12};
        p.row(columns, {"Time (GPS time)", "ZTD", "ZHD", "ZWD", "+-", "ZTD ERA5", "IWV"});
        p.row(columns, {"", "[mm]", "[mm]", "[mm]", "[mm]", "[mm]", "[kg/m2]"});
        for (std::size_t t = 0; t < c.times().size(); ++t) {
            const auto d = c.at(point.weather, t, f.variant);
            p.row(columns, {timeText(c.times()[t]), fixed(MM * d.ztdM(), 1), fixed(MM * d.zhdM, 1), fixed(MM * d.zwdM, 1),
                            fixed(MM * d.sigmaZwdM, 1), fixed(MM * d.ztdModelM(), 1), fixed(d.iwvKgM2, 2)});
        }
    }
    p.finish();
}

void CombineAnalyzer::_writeTables(const TropoCombiner& c, const CombineFindings& f) const
{
    const auto save = [this](const loki::io::CsvTable& t, const std::string& table) { t.write(_path(table)); };
    {
        const auto&         list = c.stations();
        std::vector<Spread> ours, model;
        for (std::size_t s = 0; s < list.size(); ++s) {
            ours.push_back(atStation(f.without, c, s));
            model.push_back(atStation(f.model, c, s));
        }
        loki::io::CsvTable t;
        t.addText("station", texts(list, [](const auto& s) { return s.name; }));
        t.add("lat_deg", numbers(list, [](const auto& s) { return s.weather.latDeg; }));
        t.add("lon_deg", numbers(list, [](const auto& s) { return s.weather.lonDeg; }));
        t.add("height_m", numbers(list, [](const auto& s) { return s.weather.seaLevelM; }));
        t.add("used", numbers(list, [](const auto& s) { return s.used ? 1.0 : 0.0; }));
        t.add("mean_mm", numbers(ours, [](const Spread& x) { return MM * x.mean(); }));
        t.add("std_mm", numbers(ours, [](const Spread& x) { return MM * x.deviation(); }));
        t.add("model_mean_mm", numbers(model, [](const Spread& x) { return MM * x.mean(); }));
        t.add("model_std_mm", numbers(model, [](const Spread& x) { return MM * x.deviation(); }));
        t.addText("variant", {std::string(1, combineVariantLetter(f.variant))});
        save(t, "stations");
    }
    {
        std::vector<Spread> ours, model;
        for (std::size_t k = 0; k < c.times().size(); ++k) {
            ours.push_back(atTime(f.without, c, k));
            model.push_back(atTime(f.model, c, k));
        }
        loki::io::CsvTable t;
        t.add("mjd_gps", numbers(c.times(), [](const GpsTime& x) { return mjdGps(x); }));
        t.add("stations", numbers(ours, [](const Spread& x) { return x.count; }));
        t.add("mean_mm", numbers(ours, [](const Spread& x) { return MM * x.mean(); }));
        t.add("std_mm", numbers(ours, [](const Spread& x) { return MM * x.deviation(); }));
        t.add("model_mean_mm", numbers(model, [](const Spread& x) { return MM * x.mean(); }));
        t.add("model_std_mm", numbers(model, [](const Spread& x) { return MM * x.deviation(); }));
        t.addText("variant", {std::string(1, combineVariantLetter(f.variant))});
        save(t, "times");
    }
    {
        loki::io::CsvTable t;
        t.addText("left_out", texts(f.checks, [](const auto& k) { return k.group; }));
        t.addText("variant", texts(f.checks, [](const auto& k) { return std::string(1, combineVariantLetter(k.variant)); }));
        t.addText("description", texts(f.checks, [](const auto& k) { return combineVariantName(k.variant); }));
        t.add("values", numbers(f.checks, [](const auto& k) { return static_cast<double>(k.count); }));
        t.add("mean_mm", numbers(f.checks, [](const auto& k) { return MM * k.meanM; }));
        t.add("std_mm", numbers(f.checks, [](const auto& k) { return MM * k.stdM; }));
        t.add("rms_mm", numbers(f.checks, [](const auto& k) { return MM * k.rmsM; }));
        save(t, "check");
    }
    if (f.points.empty()) return;
    struct Row { const CombinePoint* point; GpsTime time; CombinedDelay d; };
    std::vector<Row> rows;
    for (const auto& point : f.points)
        for (std::size_t k = 0; k < c.times().size(); ++k)
            rows.push_back({&point, c.times()[k], c.at(point.weather, k, f.variant)});
    loki::io::CsvTable t;
    t.addText("name", texts(rows, [](const Row& r) { return r.point->name; }));
    t.add("lat_deg", numbers(rows, [](const Row& r) { return r.point->weather.latDeg; }));
    t.add("lon_deg", numbers(rows, [](const Row& r) { return r.point->weather.lonDeg; }));
    t.add("height_m", numbers(rows, [](const Row& r) { return r.point->weather.seaLevelM; }));
    t.add("mjd_gps", numbers(rows, [](const Row& r) { return mjdGps(r.time); }));
    t.add("ztd_mm", numbers(rows, [](const Row& r) { return MM * r.d.ztdM(); }));
    t.add("zhd_mm", numbers(rows, [](const Row& r) { return MM * r.d.zhdM; }));
    t.add("zwd_mm", numbers(rows, [](const Row& r) { return MM * r.d.zwdM; }));
    t.add("sigma_zwd_mm", numbers(rows, [](const Row& r) { return MM * r.d.sigmaZwdM; }));
    t.add("model_ztd_mm", numbers(rows, [](const Row& r) { return MM * r.d.ztdModelM(); }));
    t.add("iwv_kg_m2", numbers(rows, [](const Row& r) { return r.d.iwvKgM2; }));
    save(t, "points");
}

void CombineAnalyzer::_writeMap(const TropoCombiner& c, const CombineFindings& f, const WeatherGrid& model) const
{
    const TropoCombineConfig& cfg = m_cfg.tropo.combine;
    constexpr double          HOUR_S = 3600.0, TOLERANCE_S = 1.0;
    std::vector<std::size_t>  times;
    for (std::size_t t = 0; t < c.times().size(); ++t)
        if (times.empty() || c.times()[t].totalSeconds() - c.times()[times.back()].totalSeconds()
                                 >= HOUR_S * cfg.mapIntervalH - TOLERANCE_S)
            times.push_back(t);

    // The area of the config, but not more than the weather model has.
    constexpr double ROUNDING = 1.0e-6;
    const double     south = std::max(cfg.southDeg, model.southDeg()), north = std::min(cfg.northDeg, model.northDeg());
    const double     west = std::max(cfg.westDeg, model.westDeg()), east = std::min(cfg.eastDeg, model.eastDeg());
    if (south >= north || west >= east) throw DataException("The weather model does not cover the area in tropo.combine.");
    const int rows    = static_cast<int>(std::floor((north - south) / cfg.mapStepDeg + ROUNDING)) + 1;
    const int columns = static_cast<int>(std::floor((east - west) / cfg.mapStepDeg + ROUNDING)) + 1;
    if (!cfg.mapHeightM && cfg.terrainFile.empty())
        LOKI_WARNING("There is no terrain of ERA5, the map is for the sea level. tropo.combine.map_height_m sets another height.");

    std::vector<PlaceWeather> nodes;
    for (int i = 0; i < rows; ++i)
        for (int j = 0; j < columns; ++j) {
            const double lat = north - i * cfg.mapStepDeg, lon = west + j * cfg.mapStepDeg;
            nodes.push_back(c.weather(lat, lon, cfg.mapHeightM ? *cfg.mapHeightM : model.terrainM(lat, lon).value_or(0.0)));
        }
    struct Row { const PlaceWeather* place; GpsTime time; CombinedDelay d; };
    std::vector<Row> list;
    for (const std::size_t t : times)
        for (const auto& n : nodes) list.push_back({&n, c.times()[t], c.at(n, t, f.variant)});

    loki::io::CsvTable t;
    t.add("mjd_gps", numbers(list, [](const Row& r) { return mjdGps(r.time); }));
    t.add("lat_deg", numbers(list, [](const Row& r) { return r.place->latDeg; }));
    t.add("lon_deg", numbers(list, [](const Row& r) { return r.place->lonDeg; }));
    t.add("height_m", numbers(list, [](const Row& r) { return r.place->seaLevelM; }));
    t.add("ztd_mm", numbers(list, [](const Row& r) { return MM * r.d.ztdM(); }));
    t.add("zhd_mm", numbers(list, [](const Row& r) { return MM * r.d.zhdM; }));
    t.add("zwd_mm", numbers(list, [](const Row& r) { return MM * r.d.zwdM; }));
    t.add("sigma_zwd_mm", numbers(list, [](const Row& r) { return MM * r.d.sigmaZwdM; }));
    t.add("model_zwd_mm", numbers(list, [](const Row& r) { return MM * r.d.zwdModelM; }));
    t.add("iwv_kg_m2", numbers(list, [](const Row& r) { return r.d.iwvKgM2; }));
    t.add("rows", static_cast<double>(rows));
    t.add("columns", static_cast<double>(columns));
    t.addText("variant", {std::string(1, combineVariantLetter(f.variant))});
    t.write(_path("map"));
    LOKI_INFO("Maps: " + std::to_string(times.size()) + " times, "
              + std::to_string(rows) + " x " + std::to_string(columns) + " points");
}

} // namespace loki::gnss
