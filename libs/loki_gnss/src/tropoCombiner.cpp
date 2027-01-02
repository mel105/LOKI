#include <loki/gnss/tropoCombiner.hpp>

#include <loki/core/exceptions.hpp>
#include <loki/core/logger.hpp>
#include <loki/geodesy/mapProjection.hpp>
#include <loki/gnss/troposphere.hpp>
#include <loki/math/krigingConfig.hpp>
#include <loki/math/krigingVariogram.hpp>
#include <loki/math/spatialVariogram.hpp>
#include <loki/spatial/spatialKrigingSimple.hpp>

#include <algorithm>
#include <cmath>
#include <map>
#include <numbers>
#include <utility>

using namespace loki;

namespace loki::gnss {

namespace {

constexpr double      DEG = std::numbers::pi / 180.0;
constexpr double      NAN_VALUE = std::numeric_limits<double>::quiet_NaN();
constexpr std::size_t FEWEST_STATIONS = 5;

/// Values that kriging interpolates: wet delays or their differences from the model, at the sea level.
enum class Field { DELAY = 0, DIFFERENCE = 1 };

Field fieldOf(CombineVariant v) { return v == CombineVariant::DIFFERENCE ? Field::DIFFERENCE : Field::DELAY; }

geodesy::ProjectionParameters equalArea(double latDeg, double lonDeg)
{
    geodesy::ProjectionParameters p;
    p.type = geodesy::ProjectionType::LAMBERT_AZIMUTHAL;
    p.lat0 = latDeg;
    p.lon0 = lonDeg;
    return p;
}

/// Exponential variogram with a given range; nugget and sill by weighted least squares.
loki::math::VariogramFitResult withRange(const std::vector<loki::math::VariogramPoint>& empirical, double range)
{
    double n = 0.0, x = 0.0, y = 0.0, xx = 0.0, xy = 0.0;
    for (const auto& p : empirical) {
        const double shape = 1.0 - std::exp(-p.lag / range), w = p.count;
        n += w;
        x += w * shape;
        y += w * p.gamma;
        xx += w * shape * shape;
        xy += w * shape * p.gamma;
    }
    double slope  = (n * xy - x * y) / (n * xx - x * x);
    double nugget = (y - slope * x) / n;
    if (nugget < 0.0) {
        nugget = 0.0;
        slope  = xy / xx;
    }
    loki::math::VariogramFitResult out{};
    out.model  = "exponential";
    out.nugget = nugget;
    out.sill   = nugget + std::max(0.0, slope);
    out.range  = range;
    return out;
}

} // namespace

CombineVariant combineVariantFromString(const std::string& letter)
{
    for (const auto v : COMBINE_VARIANTS)
        if (letter.size() == 1 && (letter[0] & ~0x20) == combineVariantLetter(v)) return v;
    throw ConfigException("The variant of the combination must be A, B, C, D, E or F, not '" + letter + "'.");
}

char combineVariantLetter(CombineVariant variant) { return static_cast<char>('A' + static_cast<int>(variant)); }

std::string combineVariantName(CombineVariant variant)
{
    switch (variant) {
        case CombineVariant::GNSS:       return "wet delay only from GNSS";
        case CombineVariant::GNSS_MORE:  return "GNSS 5 mm, model 10 mm";
        case CombineVariant::KRIGING:    return "GNSS by kriging, model 10 mm";
        case CombineVariant::EQUAL:      return "GNSS 10 mm, model 10 mm";
        case CombineVariant::MODEL:      return "only the weather model";
        case CombineVariant::DIFFERENCE: return "model + differences of GNSS";
    }
    return {};
}

std::vector<std::string> correctSeaLevels(std::vector<TropoStation>& stations, const Gpt3& gpt3)
{
    constexpr double         TOLERANCE_M = 10.0;
    std::vector<std::string> out;
    for (auto& s : stations) {
        const double geoid = gpt3.at(s.latDeg * DEG, s.lonDeg * DEG, s.heightM, 1.0).undulationM;
        if (std::abs(s.heightM - s.seaLevelM - geoid) <= TOLERANCE_M) continue;
        s.seaLevelM = s.heightM - geoid;
        out.push_back(s.name);
    }
    return out;
}

PlaceWeather::Step PlaceWeather::at(const GpsTime& time) const
{
    const double t     = time.totalSeconds();
    const auto   after = std::lower_bound(steps.begin(), steps.end(), t,
                                          [](const Step& s, double value) { return s.timeS < value; });
    if (after == steps.end() || (after == steps.begin() && after->timeS > t))
        throw DataException("The weather model does not cover the time.");
    if (after->timeS == t) return *after;
    const Step &  a = *(after - 1), &b = *after;
    const double  f    = (t - a.timeS) / (b.timeS - a.timeS);
    const auto    mean = [f](double x, double y) { return x + f * (y - x); };
    return {t, mean(a.zhdM, b.zhdM), mean(a.zwdM, b.zwdM), mean(a.seaFactor, b.seaFactor),
            mean(a.meanTempK, b.meanTempK)};
}

struct TropoCombiner::Impl {
    Impl(const WeatherGrid& grid)
        : model(grid), projection(equalArea(0.5 * (grid.northDeg() + grid.southDeg()),
                                            0.5 * (grid.westDeg() + grid.eastDeg())),
                                  loki::math::makeEllipsoid(loki::math::EllipsoidModel::WGS84))
    {}

    /// Stations of one time without one group, ready for interpolation.
    struct Network {
        std::unique_ptr<spatial::SpatialSimpleKriging> kriging;    ///< Empty = too few stations.
    };

    const WeatherGrid&               model;
    geodesy::MapProjection           projection;
    std::vector<GpsTime>             times;
    std::vector<CombineStation>      stations;
    std::vector<loki::math::SpatialPoint> places;                       ///< On the map [km].
    std::size_t                      placeCount{0};
    std::vector<std::vector<double>> values[2];                         ///< Field -> station -> time, at the sea level.
    loki::math::VariogramFitResult   variogram[2];
    std::vector<Network>             all[2];                            ///< With every station, for every time.

    [[nodiscard]] loki::math::SpatialPoint onMap(double latDeg, double lonDeg) const
    {
        constexpr double KM = 1.0e-3;
        const auto       p  = projection.forward(latDeg, lonDeg);
        return {KM * p.easting, KM * p.northing, 0.0};
    }

    /// Stations of a time except those where leftOut(index) is true.
    template <typename LeftOut>
    [[nodiscard]] Network network(Field field, std::size_t time, const LeftOut& leftOut) const
    {
        const auto                            f = static_cast<std::size_t>(field);
        std::vector<loki::math::SpatialPoint> points;
        double                                sum = 0.0;
        for (std::size_t s = 0; s < stations.size(); ++s) {
            const double v = values[f][s][time];
            if (!std::isfinite(v) || !stations[s].used || leftOut(s)) continue;
            points.push_back({places[s].x, places[s].y, v});
            sum += v;
        }
        Network out;
        if (points.size() < FEWEST_STATIONS - 1) return out;
        constexpr double CONFIDENCE = 0.95;
        out.kriging = std::make_unique<spatial::SpatialSimpleKriging>(sum / static_cast<double>(points.size()), CONFIDENCE);
        out.kriging->fit(points, variogram[f]);
        return out;
    }

    /// Variogram of differences inside each time, all times together.
    void fitVariogram(Field field)
    {
        const auto f = static_cast<std::size_t>(field);
        double     longest = 0.0;
        for (const auto& a : places)
            for (const auto& b : places) longest = std::max(longest, std::hypot(a.x - b.x, a.y - b.y));
        constexpr int BINS = 15;
        struct Bin { double sum{0.0}; long long count{0}; };
        std::map<double, Bin> bins;
        for (std::size_t t = 0; t < times.size(); ++t) {
            std::vector<loki::math::SpatialPoint> points;
            for (std::size_t s = 0; s < stations.size(); ++s)
                if (const double v = values[f][s][t]; stations[s].used && std::isfinite(v)) points.push_back({places[s].x, places[s].y, v});
            if (points.size() < FEWEST_STATIONS) continue;
            for (const auto& b : loki::math::computeSpatialVariogram(points, BINS, 0.5 * longest)) {
                Bin& bin = bins[b.lag];
                bin.sum += b.gamma * b.count;
                bin.count += b.count;
            }
        }
        std::vector<loki::math::VariogramPoint> empirical;
        for (const auto& [lag, bin] : bins)
            empirical.push_back({lag, bin.sum / static_cast<double>(bin.count), static_cast<int>(bin.count)});
        KrigingVariogramConfig cfg;
        cfg.model    = "exponential";
        cfg.nLagBins = BINS;
        variogram[f] = loki::math::fitSpatialVariogram(empirical, cfg);
        // Delays that change like a slope over the whole area give a range without a limit.
        if (!(variogram[f].range <= longest)) variogram[f] = withRange(empirical, longest);
        // Noise of GNSS; without it two stations next to each other make the kriging unstable.
        constexpr double NOISE_M = 1.0e-3;
        auto&            v = variogram[f];
        v.nugget = std::max(v.nugget, NOISE_M * NOISE_M);
        v.sill   = std::max(v.sill, 2.0 * v.nugget);
    }

    [[nodiscard]] CombinedDelay delay(const PlaceWeather::Step& w, const loki::math::SpatialPoint& place,
                                      const Network* network, CombineVariant variant) const
    {
        CombinedDelay d;
        d.zhdM      = w.zhdM;
        d.zwdModelM = d.zwdM = w.zwdM;
        d.sigmaZwdM = NAN_VALUE;
        if (variant != CombineVariant::MODEL) {
            if (network == nullptr || !network->kriging) {
                d.zwdM = NAN_VALUE;
            } else {
                const auto   p = network->kriging->predictAt(place.x, place.y);
                const double gnss = p.value / w.seaFactor;
                d.sigmaZwdM = std::sqrt(std::max(0.0, p.variance)) / w.seaFactor;
                constexpr double SIGMA_M = 0.010, SIGMA_LESS_M = 0.005;
                const auto       weighted = [&](double sigmaGnss) {
                    const double a = 1.0 / (sigmaGnss * sigmaGnss), b = 1.0 / (SIGMA_M * SIGMA_M);
                    return (a * gnss + b * w.zwdM) / (a + b);
                };
                switch (variant) {
                    case CombineVariant::GNSS:       d.zwdM = gnss; break;
                    case CombineVariant::GNSS_MORE:  d.zwdM = weighted(SIGMA_LESS_M); break;
                    case CombineVariant::KRIGING:    d.zwdM = weighted(std::max(1.0e-6, d.sigmaZwdM)); break;
                    case CombineVariant::EQUAL:      d.zwdM = weighted(SIGMA_M); break;
                    case CombineVariant::DIFFERENCE: d.zwdM = w.zwdM + gnss; break;
                    case CombineVariant::MODEL:      break;
                }
            }
        }
        // Air over high mountains is dry and a noise could give less than nothing.
        if (std::isfinite(d.zwdM)) d.zwdM = std::max(0.0, d.zwdM);
        d.iwvKgM2 = IwvConverter::zwdToIwv(d.zwdM, w.meanTempK);
        return d;
    }
};

TropoCombiner::TropoCombiner(const std::vector<TropoStation>& stations, const WeatherGrid& model, const GpsTime& first,
                             const GpsTime& last)
    : m_impl(std::make_unique<Impl>(model))
{
    Impl&        m     = *m_impl;
    const double begin = std::max(first.totalSeconds(), model.times().front().totalSeconds());
    const double end   = last.totalSeconds(), modelEnd = model.times().back().totalSeconds();
    std::map<long long, GpsTime> times;
    for (const auto& s : stations)
        for (const auto& e : s.epochs)
            if (const double t = e.time.totalSeconds(); t >= begin && t < end && t <= modelEnd) times[std::llround(t)] = e.time;
    if (times.empty()) throw DataException("The stations and the weather model have no common time.");
    std::map<long long, std::size_t> index;
    for (const auto& [key, time] : times) {
        index[key] = m.times.size();
        m.times.push_back(time);
    }
    for (const auto& s : stations) {
        if (!std::isfinite(s.seaLevelM) || !model.covers(s.latDeg, s.lonDeg)) continue;
        CombineStation c;
        c.name = s.name;
        c.ztdM.assign(m.times.size(), NAN_VALUE);
        bool any = false;
        for (const auto& e : s.epochs)
            if (const auto found = index.find(std::llround(e.time.totalSeconds())); found != index.end()) {
                c.ztdM[found->second] = e.ztdM;
                any = true;
            }
        if (!any) continue;
        c.weather = weather(s.latDeg, s.lonDeg, s.seaLevelM);
        const auto here = m.onMap(s.latDeg, s.lonDeg);
        c.place         = m.placeCount;
        constexpr double SAME_PLACE_KM = 10.0;
        for (std::size_t k = 0; k < m.places.size(); ++k)
            if (std::hypot(m.places[k].x - here.x, m.places[k].y - here.y) < SAME_PLACE_KM) c.place = m.stations[k].place;
        if (c.place == m.placeCount) ++m.placeCount;
        m.places.push_back(here);
        m.stations.push_back(std::move(c));
    }
    if (m.stations.size() < FEWEST_STATIONS)
        throw DataException("Only " + std::to_string(m.stations.size()) + " stations are in the area of the weather model, "
                            "at least " + std::to_string(FEWEST_STATIONS) + " are needed.");
    for (const auto& s : m.stations) {
        std::vector<double> delay, difference;
        for (std::size_t t = 0; t < m.times.size(); ++t) {
            const auto   w   = s.weather.at(m.times[t]);
            const double zwd = s.ztdM[t] - w.zhdM;
            delay.push_back(zwd * w.seaFactor);
            difference.push_back((zwd - w.zwdM) * w.seaFactor);
        }
        m.values[0].push_back(std::move(delay));
        m.values[1].push_back(std::move(difference));
    }
    _leaveOutWrong();
    for (const Field field : {Field::DELAY, Field::DIFFERENCE}) {
        m.fitVariogram(field);
        for (std::size_t t = 0; t < m.times.size(); ++t)
            m.all[static_cast<std::size_t>(field)].push_back(m.network(field, t, [](std::size_t) { return false; }));
    }
}

void TropoCombiner::_leaveOutWrong()
{
    Impl&            m = *m_impl;
    // A wrong height or antenna shifts all values of a station. 1.48 times the median of errors is their sigma.
    constexpr double MOST_SIGMAS = 4.0, SIGMA_FROM_MEDIAN = 1.4826, SMALLEST_M = 0.010;
    for (std::size_t left = m.stations.size() / 4; left > 0; --left) {
        m.fitVariogram(Field::DIFFERENCE);
        const auto          computed = withoutStations(0, {CombineVariant::DIFFERENCE}).front();
        std::vector<double> errors, sorted;
        for (std::size_t s = 0; s < computed.size(); ++s) {
            double sum = 0.0, n = 0.0;
            for (std::size_t t = 0; t < computed[s].size(); ++t)
                if (const double d = computed[s][t] - m.stations[s].ztdM[t]; std::isfinite(d)) {
                    sum += d;
                    n += 1.0;
                }
            errors.push_back(m.stations[s].used && n > 0.0 ? std::abs(sum / n) : 0.0);
            if (errors.back() > 0.0) sorted.push_back(errors.back());
        }
        if (sorted.size() <= FEWEST_STATIONS) return;
        std::nth_element(sorted.begin(), sorted.begin() + static_cast<std::ptrdiff_t>(sorted.size() / 2), sorted.end());
        const double sigma = SIGMA_FROM_MEDIAN * sorted[sorted.size() / 2];
        const auto   worst = std::max_element(errors.begin(), errors.end());
        if (*worst < SMALLEST_M || *worst < MOST_SIGMAS * sigma) return;
        m.stations[static_cast<std::size_t>(worst - errors.begin())].used = false;
    }
}

TropoCombiner::~TropoCombiner()                                   = default;
TropoCombiner::TropoCombiner(TropoCombiner&&) noexcept            = default;
TropoCombiner& TropoCombiner::operator=(TropoCombiner&&) noexcept = default;

const std::vector<GpsTime>&        TropoCombiner::times() const { return m_impl->times; }
const std::vector<CombineStation>& TropoCombiner::stations() const { return m_impl->stations; }

PlaceWeather TropoCombiner::weather(double latDeg, double lonDeg, double seaLevelM) const
{
    PlaceWeather out{latDeg, lonDeg, seaLevelM, {}};
    const double lat = latDeg * DEG;
    const auto&  times = m_impl->model.times();
    for (std::size_t t = 0; t < times.size(); ++t) {
        // Only the times around the results.
        if (t + 1 < times.size() && times[t + 1].totalSeconds() <= m_impl->times.front().totalSeconds()) continue;
        if (t > 0 && times[t - 1].totalSeconds() >= m_impl->times.back().totalSeconds()) break;
        const WeatherEpoch e = m_impl->model.profile(t, latDeg, lonDeg);
        // The height over the sea level instead of the ellipsoid changes the hydrostatic delay by 0.03 mm.
        const WeatherColumn c   = weatherColumn(e, lat, seaLevelM, 0.0);
        const double        sea = weatherPressure(e, lat, 0.0);
        out.steps.push_back({c.time.totalSeconds(), c.zhdM, c.zwdM, zwdAtPressure(1.0, c.pressureHpa, sea, c.decay.gamma),
                             c.meanTempK});
    }
    return out;
}

CombinedDelay TropoCombiner::at(const PlaceWeather& place, std::size_t time, CombineVariant variant) const
{
    return m_impl->delay(place.at(m_impl->times.at(time)), m_impl->onMap(place.latDeg, place.lonDeg),
                         &m_impl->all[static_cast<std::size_t>(fieldOf(variant))][time], variant);
}

std::vector<StationDelays> TropoCombiner::withoutStations(int groups, const std::vector<CombineVariant>& variants) const
{
    const Impl&                m = *m_impl;
    const std::size_t          n = m.stations.size();
    const std::size_t          count = groups > 0 ? std::min(static_cast<std::size_t>(groups), m.placeCount) : m.placeCount;
    std::vector<StationDelays> out(variants.size(), StationDelays(n, std::vector<double>(m.times.size(), NAN_VALUE)));
    for (std::size_t t = 0; t < m.times.size(); ++t)
        for (std::size_t g = 0; g < count; ++g) {
            const auto    leftOut = [&](std::size_t s) { return m.stations[s].place % count == g; };
            Impl::Network net[2];
            for (const Field field : {Field::DELAY, Field::DIFFERENCE})
                if (std::any_of(variants.begin(), variants.end(),
                                [field](CombineVariant v) { return v != CombineVariant::MODEL && fieldOf(v) == field; }))
                    net[static_cast<std::size_t>(field)] = m.network(field, t, leftOut);
            for (std::size_t s = 0; s < n; ++s) {
                if (!leftOut(s)) continue;
                const auto weather = m.stations[s].weather.at(m.times[t]);
                for (std::size_t v = 0; v < variants.size(); ++v)
                    out[v][s][t] = m.delay(weather, m.places[s], &net[static_cast<std::size_t>(fieldOf(variants[v]))],
                                           variants[v]).ztdM();
            }
        }
    return out;
}

std::vector<CombineCheck> TropoCombiner::check(int groups) const
{
    const auto                computed = withoutStations(groups, COMBINE_VARIANTS);
    std::vector<CombineCheck> out;
    for (std::size_t v = 0; v < computed.size(); ++v) {
        CombineCheck c;
        c.group   = groups <= 0 ? "one place" : groups == 2 ? "a half" : groups == 3 ? "a third" : "1/" + std::to_string(groups);
        c.variant = COMBINE_VARIANTS[v];
        double sum = 0.0, squares = 0.0;
        for (std::size_t s = 0; s < computed[v].size(); ++s)
            for (std::size_t t = 0; m_impl->stations[s].used && t < m_impl->times.size(); ++t) {
                const double d = computed[v][s][t] - m_impl->stations[s].ztdM[t];
                if (!std::isfinite(d)) continue;
                sum += d;
                squares += d * d;
                ++c.count;
            }
        const double n = std::max(1.0, static_cast<double>(c.count));
        c.meanM = sum / n;
        c.rmsM  = std::sqrt(squares / n);
        c.stdM  = std::sqrt(std::max(0.0, squares / n - c.meanM * c.meanM));
        out.push_back(std::move(c));
    }
    return out;
}

double TropoCombiner::rangeKm(CombineVariant variant) const
{
    return m_impl->variogram[static_cast<std::size_t>(fieldOf(variant))].range;
}

} // namespace loki::gnss
