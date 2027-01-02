#include <loki/gnss/tecMapper.hpp>

#include <loki/core/exceptions.hpp>
#include <loki/geodesy/mapProjection.hpp>
#include <loki/math/ellipsoid.hpp>
#include <loki/math/krigingConfig.hpp>
#include <loki/math/scatterSurface.hpp>
#include <loki/math/spatialVariogram.hpp>

#include <Eigen/Dense>

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <optional>
#include <set>

using namespace loki;

namespace loki::gnss {

namespace {

constexpr double      NONE             = std::numeric_limits<double>::quiet_NaN();
constexpr double      KM               = 1.0e-3;
constexpr std::size_t FEWEST_STATIONS  = 3;
constexpr std::size_t FEWEST_POINTS    = 12;
constexpr double      END_PART         = 0.34;      // of the longest gap: a half of the usual step of samples
constexpr double      MIN_NOISE_TECU2  = 0.04;      // two stations next to each other never agree better
constexpr double      FILTER_MIN_TECU  = 3.0;       // smaller differences are never extreme
constexpr double      FILTER_SIGMAS    = 5.0;
constexpr double      MAD_TO_SIGMA     = 1.4826;
constexpr double      QUANTILE         = 0.025;     // of the filter "quantile"
constexpr double      NEAREST_KM       = 1.0e-3;    // the same place
constexpr std::size_t TUNING_EPOCHS    = 6;         // to choose the smoothing
constexpr std::array<double, 6> SMOOTHING{1.0e-4, 1.0e-3, 3.0e-3, 1.0e-2, 3.0e-2, 1.0e-1};

double quantile(std::vector<double> v, double part)
{
    const auto k = static_cast<std::ptrdiff_t>(part * static_cast<double>(v.size() - 1) + 0.5);
    std::nth_element(v.begin(), v.begin() + k, v.end());
    return v[static_cast<std::size_t>(k)];
}

} // namespace

TecMethod tecMethodFromString(const std::string& name)
{
    for (const auto m : TEC_METHODS)
        if (name == tecMethodName(m)) return m;
    throw ConfigException("The method of the TEC map must be 'idw', 'tps' or 'kriging', not '" + name + "'.");
}

std::string tecMethodName(TecMethod method)
{
    switch (method) {
        case TecMethod::IDW:     return "idw";
        case TecMethod::TPS:     return "tps";
        case TecMethod::KRIGING: return "kriging";
    }
    return {};
}

double TecGrid::at(double lat, double lon) const
{
    const auto place = [](const std::vector<double>& axis, double v) {
        return (v - axis.front()) / (axis[1] - axis[0]);
    };
    constexpr double TOLERANCE = 1.0e-9;
    const double r = place(latDeg, lat), c = place(lonDeg, lon);
    const double rows = static_cast<double>(latDeg.size() - 1), columns = static_cast<double>(lonDeg.size() - 1);
    if (r < -TOLERANCE || c < -TOLERANCE || r > rows + TOLERANCE || c > columns + TOLERANCE) return NONE;
    const auto   i = std::min(static_cast<std::size_t>(std::max(r, 0.0)), latDeg.size() - 2);
    const auto   j = std::min(static_cast<std::size_t>(std::max(c, 0.0)), lonDeg.size() - 2);
    const double p = r - static_cast<double>(i), q = c - static_cast<double>(j);
    return (1.0 - p) * ((1.0 - q) * values[i][j].vtecTecu + q * values[i][j + 1].vtecTecu)
         + p * ((1.0 - q) * values[i + 1][j].vtecTecu + q * values[i + 1][j + 1].vtecTecu);
}

struct TecMapper::Impl {
    explicit Impl(const IonoMapConfig& c) : cfg(c), projection(_projection(c)) {}

    static geodesy::MapProjection _projection(const IonoMapConfig& c)
    {
        geodesy::ProjectionParameters p;
        p.type = geodesy::ProjectionType::LAMBERT_AZIMUTHAL;
        p.lat0 = 0.5 * (c.southDeg + c.northDeg);
        p.lon0 = 0.5 * (c.westDeg + c.eastDeg);
        return {p, loki::math::makeEllipsoid(loki::math::EllipsoidModel::WGS84)};
    }

    IonoMapConfig                                         cfg;
    geodesy::MapProjection                                projection;
    std::vector<TecEpoch>                                 epochs;
    loki::math::VariogramFitResult                        variogram{};
    double                                                smoothing{SMOOTHING[3]};
    /// Surface of every epoch for TPS and kriging, from the used points.
    std::vector<std::optional<loki::math::ScatterSurface>> tps, kriging;

    [[nodiscard]] loki::math::SurfaceModel model(TecMethod method) const
    {
        loki::math::SurfaceModel m;
        m.slope = true;
        if (method == TecMethod::TPS) {
            m.kernel = loki::math::SurfaceKernel::THIN_PLATE;
            m.noise  = smoothing;
        } else {
            m.sill  = variogram.sill - variogram.nugget;
            m.range = variogram.range;
            m.noise = variogram.nugget;
        }
        return m;
    }

    [[nodiscard]] static std::vector<loki::math::SurfacePoint> usedPoints(const TecEpoch& e)
    {
        std::vector<loki::math::SurfacePoint> out;
        for (const auto& p : e.points)
            if (p.used) out.push_back({p.x, p.y, p.vtecTecu, p.station});
        return out;
    }

    /// Distance to the nearest used point, of another station when `without` is given [km].
    [[nodiscard]] static double nearest(const TecEpoch& e, double x, double y, std::optional<std::size_t> without = {})
    {
        double best = std::numeric_limits<double>::infinity();
        for (const auto& p : e.points)
            if (p.used && p.station != without) best = std::min(best, std::hypot(x - p.x, y - p.y));
        return best;
    }

    [[nodiscard]] double idw(const TecEpoch& e, double x, double y, double power,
                             std::optional<std::size_t> without = {}) const
    {
        std::vector<std::pair<double, double>> near;
        for (const auto& p : e.points)
            if (p.used && p.station != without) near.emplace_back(std::hypot(x - p.x, y - p.y), p.vtecTecu);
        const auto n = std::min(near.size(), static_cast<std::size_t>(cfg.idwPoints));
        if (n == 0) return NONE;
        std::partial_sort(near.begin(), near.begin() + static_cast<std::ptrdiff_t>(n), near.end());
        double sum = 0.0, weights = 0.0;
        for (std::size_t i = 0; i < n; ++i) {
            const double w = std::pow(std::max(near[i].first, NEAREST_KM), -power);
            sum += w * near[i].second;
            weights += w;
        }
        return sum / weights;
    }

    void solve(std::size_t k, TecMethod method)
    {
        auto& list = method == TecMethod::TPS ? tps : kriging;
        list[k].emplace(usedPoints(epochs[k]), model(method));
    }

    /// Values without their stations. A point that is not used is computed from all the others.
    [[nodiscard]] std::vector<double> without(std::size_t k, TecMethod method, double power) const
    {
        const TecEpoch&     e = epochs[k];
        std::vector<double> out(e.points.size(), NONE);
        std::vector<double> surface;
        const auto*         fitted = method == TecMethod::TPS ? &tps[k] : &kriging[k];
        if (method != TecMethod::IDW) surface = (*fitted)->withoutGroups();
        for (std::size_t i = 0, u = 0; i < e.points.size(); ++i) {
            const TecPoint&   p    = e.points[i];
            const std::size_t mine = u;
            if (p.used) ++u;
            if (nearest(e, p.x, p.y, p.station) > cfg.maxDistanceKm) continue;
            if (method == TecMethod::IDW) out[i] = idw(e, p.x, p.y, power, p.station);
            else out[i] = p.used ? surface[mine] : (*fitted)->valueAt(p.x, p.y);
        }
        return out;
    }

    /// Differences of the points from the map without their station, over the given epochs.
    [[nodiscard]] std::vector<double> errors(TecMethod method, std::size_t step) const
    {
        std::vector<double> out;
        for (std::size_t k = 0; k < epochs.size(); k += step) {
            const auto values = without(k, method, cfg.idwPower);
            for (std::size_t i = 0; i < values.size(); ++i)
                if (std::isfinite(values[i]) && epochs[k].points[i].used)
                    out.push_back(epochs[k].points[i].vtecTecu - values[i]);
        }
        return out;
    }

    /// Values of an epoch without the best plane: the variogram is for what the trend does not describe.
    [[nodiscard]] static std::vector<loki::math::SpatialPoint> withoutSlope(const TecEpoch& e)
    {
        const auto      points = usedPoints(e);
        const auto      n      = static_cast<Eigen::Index>(points.size());
        Eigen::MatrixXd a(n, 3);
        Eigen::VectorXd v(n);
        for (Eigen::Index i = 0; i < n; ++i) {
            const auto& p = points[static_cast<std::size_t>(i)];
            a.row(i) << 1.0, KM * p.x, KM * p.y;
            v(i) = p.value;
        }
        const Eigen::VectorXd r = v - a * a.colPivHouseholderQr().solve(v);
        std::vector<loki::math::SpatialPoint> out;
        for (Eigen::Index i = 0; i < n; ++i)
            out.push_back({points[static_cast<std::size_t>(i)].x, points[static_cast<std::size_t>(i)].y, r(i)});
        return out;
    }

    void fitVariogram()
    {
        constexpr int BINS = 15;
        double        longest = 0.0;
        for (const auto& e : epochs)
            for (const auto& p : e.points) longest = std::max(longest, 2.0 * std::hypot(p.x, p.y));
        struct Bin { double lag{0.0}, sum{0.0}; long long count{0}; };
        std::map<long long, Bin> bins;
        const double             width = 0.5 * longest / BINS;
        for (const auto& e : epochs)
            for (const auto& b : loki::math::computeSpatialVariogram(withoutSlope(e), BINS, 0.5 * longest)) {
                Bin& bin = bins[static_cast<long long>(b.lag / width)];
                bin.lag += b.lag * b.count;
                bin.sum += b.gamma * b.count;
                bin.count += b.count;
            }
        std::vector<loki::math::VariogramPoint> empirical;
        for (const auto& [key, b] : bins) {
            const auto n = static_cast<double>(b.count);
            empirical.push_back({b.lag / n, b.sum / n, static_cast<int>(b.count)});
        }
        KrigingVariogramConfig c;
        c.model    = "exponential";
        c.nLagBins = BINS;
        variogram  = loki::math::fitSpatialVariogram(empirical, c);
        // Only the growth at short distances is known when the range is longer than the data: it must stay.
        const double range = std::clamp(variogram.range, width, longest);
        variogram.sill     = variogram.nugget + (variogram.sill - variogram.nugget) * std::min(1.0, range / variogram.range);
        variogram.range    = range;
        variogram.nugget   = std::max(variogram.nugget, MIN_NOISE_TECU2);
        variogram.sill     = std::max(variogram.sill, 2.0 * variogram.nugget);
    }

    void chooseSmoothing()
    {
        const std::size_t step = std::max<std::size_t>(1, epochs.size() / TUNING_EPOCHS);
        double            best = std::numeric_limits<double>::infinity(), chosen = smoothing;
        for (const double s : SMOOTHING) {
            smoothing = s;
            for (std::size_t k = 0; k < epochs.size(); k += step) solve(k, TecMethod::TPS);
            double     sum  = 0.0;
            const auto list = errors(TecMethod::TPS, step);
            for (const double e : list) sum += e * e;
            if (!list.empty() && sum < best) {
                best   = sum;
                chosen = s;
            }
        }
        smoothing = chosen;
    }

    void fit()
    {
        fitVariogram();
        for (std::size_t k = 0; k < epochs.size(); ++k) solve(k, TecMethod::KRIGING);
    }

    /// Leaves out values that disagree with the map without their station.
    bool filter()
    {
        if (cfg.filter == "none") return false;
        auto all = errors(TecMethod::KRIGING, 1);
        if (all.empty()) return false;
        double low = quantile(all, QUANTILE), high = quantile(all, 1.0 - QUANTILE);
        if (cfg.filter == "robust") {
            const double middle = quantile(all, 0.5);
            for (double& e : all) e = std::abs(e - middle);
            const double limit = std::max(FILTER_MIN_TECU, FILTER_SIGMAS * MAD_TO_SIGMA * quantile(all, 0.5));
            low                = middle - limit;
            high               = middle + limit;
        }
        bool changed = false;
        for (std::size_t k = 0; k < epochs.size(); ++k) {
            const auto values = without(k, TecMethod::KRIGING, 0.0);
            for (std::size_t i = 0; i < values.size(); ++i) {
                const double e = epochs[k].points[i].vtecTecu - values[i];
                if (std::isfinite(e) && (e < low || e > high)) {
                    epochs[k].points[i].used = false;
                    changed                  = true;
                }
            }
        }
        return changed;
    }
};

TecMapper::~TecMapper()                               = default;
TecMapper::TecMapper(TecMapper&&) noexcept            = default;
TecMapper& TecMapper::operator=(TecMapper&&) noexcept = default;

TecMapper::TecMapper(const std::vector<TecStation>& stations, const std::vector<GpsTime>& times,
                     const IonoMapConfig& cfg, double maxGapS)
    : m_impl(std::make_unique<Impl>(cfg))
{
    Impl& m = *m_impl;
    if (stations.size() < FEWEST_STATIONS)
        throw DataException("A TEC map needs at least " + std::to_string(FEWEST_STATIONS) + " stations, there are "
                            + std::to_string(stations.size()) + ".");
    for (const GpsTime& time : times) {
        TecEpoch         e{time, {}};
        const double     t = time.totalSeconds();
        std::set<std::size_t> seen;
        for (std::size_t s = 0; s < stations.size(); ++s)
            for (const auto& arc : stations[s].tec->arcs) {
                const auto after = std::lower_bound(arc.samples.begin(), arc.samples.end(), t,
                    [](const TecSample& a, double value) { return a.time.totalSeconds() < value; });
                if (arc.samples.empty()) continue;
                // Before the first and after the last sample that sample is used when it is close.
                const TecSample &b   = after == arc.samples.end() ? arc.samples.back() : *after;
                const TecSample &a   = after == arc.samples.begin() ? b : *(after - 1);
                const double     gap = b.time.totalSeconds() - a.time.totalSeconds();
                if (gap > maxGapS || (gap == 0.0 && std::abs(b.time.totalSeconds() - t) > END_PART * maxGapS)) continue;
                const double f = gap > 0.0 ? (t - a.time.totalSeconds()) / gap : 0.0;
                TecPoint     p;
                p.station          = s;
                p.satellite        = arc.satellite;
                p.pierce.latDeg    = a.pierce.latDeg + f * (b.pierce.latDeg - a.pierce.latDeg);
                p.pierce.lonDeg    = a.pierce.lonDeg + f * std::remainder(b.pierce.lonDeg - a.pierce.lonDeg, 360.0);
                p.vtecTecu         = a.vtecTecu + f * (b.vtecTecu - a.vtecTecu);
                const auto onMap   = m.projection.forward(p.pierce.latDeg, p.pierce.lonDeg);
                p.x                = KM * onMap.easting;
                p.y                = KM * onMap.northing;
                e.points.push_back(std::move(p));
                seen.insert(s);
            }
        if (seen.size() >= FEWEST_STATIONS && e.points.size() >= FEWEST_POINTS) m.epochs.push_back(std::move(e));
    }
    if (m.epochs.empty()) throw DataException("No time has signals of at least three stations for a TEC map.");
    m.tps.resize(m.epochs.size());
    m.kriging.resize(m.epochs.size());
    m.fit();
    if (m.filter()) m.fit();
    m.chooseSmoothing();
    for (std::size_t k = 0; k < m.epochs.size(); ++k) m.solve(k, TecMethod::TPS);
}

const std::vector<TecEpoch>& TecMapper::epochs() const { return m_impl->epochs; }

const loki::math::VariogramFitResult& TecMapper::variogram() const { return m_impl->variogram; }

double TecMapper::smoothing() const { return m_impl->smoothing; }

TecValue TecMapper::at(std::size_t epoch, double latDeg, double lonDeg, TecMethod method) const
{
    const Impl&     m = *m_impl;
    const TecEpoch& e = m.epochs.at(epoch);
    const auto      p = m.projection.forward(latDeg, lonDeg);
    const double    x = KM * p.easting, y = KM * p.northing;
    TecValue        out;
    if (Impl::nearest(e, x, y) > m.cfg.maxDistanceKm) return out;
    switch (method) {
        case TecMethod::IDW: out.vtecTecu = m.idw(e, x, y, m.cfg.idwPower); break;
        case TecMethod::TPS: out.vtecTecu = m.tps[epoch]->valueAt(x, y); break;
        case TecMethod::KRIGING: {
            const auto v  = m.kriging[epoch]->at(x, y);
            out.vtecTecu  = v.value;
            out.sigmaTecu = std::sqrt(v.variance);
            break;
        }
    }
    return out;
}

TecGrid TecMapper::grid(std::size_t epoch, TecMethod method) const
{
    const IonoMapConfig& c = m_impl->cfg;
    TecGrid              out;
    out.time        = m_impl->epochs.at(epoch).time;
    const auto axis = [](double first, double last, double step) {
        std::vector<double> v;
        const auto          n = static_cast<std::size_t>(std::llround((last - first) / step)) + 1;
        for (std::size_t i = 0; i < n; ++i) v.push_back(first + static_cast<double>(i) * step);
        return v;
    };
    out.latDeg = axis(c.southDeg, c.northDeg, c.latStepDeg);
    out.lonDeg = axis(c.westDeg, c.eastDeg, c.lonStepDeg);
    for (const double lat : out.latDeg) {
        auto& row = out.values.emplace_back();
        for (const double lon : out.lonDeg) row.push_back(at(epoch, lat, lon, method));
    }
    return out;
}

std::vector<double> TecMapper::withoutStation(std::size_t epoch, TecMethod method) const
{
    return m_impl->without(epoch, method, m_impl->cfg.idwPower);
}

std::vector<double> TecMapper::withoutStationIdw(std::size_t epoch, double power) const
{
    return m_impl->without(epoch, TecMethod::IDW, power);
}

} // namespace loki::gnss
