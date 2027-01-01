#include <loki/geodesy/satellitePass.hpp>

#include <loki/core/exceptions.hpp>
#include <loki/geodesy/coordTransform.hpp>

#include <algorithm>
#include <cmath>
#include <numbers>

using namespace loki;

namespace loki::geodesy {

namespace {

constexpr double PI          = std::numbers::pi;
constexpr double TO_DEG      = 180.0 / PI;
constexpr double DARK        = -6.0 / TO_DEG;       // the Sun at the end of the civil twilight
constexpr double SCAN_ANGLE  = 0.035;               // rad of the orbit at the perigee between two samples
constexpr double LONGEST     = 300.0;               // s
constexpr double PRECISION   = 0.01;                // s
constexpr int    TRACK_PARTS = 120;

/// Time where the condition changes, it holds at inside and not at outside [s].
template <typename Condition>
double border(double inside, double outside, const Condition& holds)
{
    while (std::abs(outside - inside) > PRECISION) {
        const double middle = 0.5 * (inside + outside);
        (holds(middle) ? inside : outside) = middle;
    }
    return inside;
}

/// Time of the largest value between two times, by the golden section.
template <typename Value>
double highest(double a, double b, const Value& value)
{
    const double ratio = 0.5 * (std::sqrt(5.0) - 1.0);
    double       c = b - ratio * (b - a), d = a + ratio * (b - a);
    double       fc = value(c), fd = value(d);
    while (b - a > PRECISION) {
        if (fc > fd) {
            b  = d;
            d  = c;
            fd = fc;
            c  = b - ratio * (b - a);
            fc = value(c);
        } else {
            a  = c;
            c  = d;
            fc = fd;
            d  = a + ratio * (b - a);
            fd = value(d);
        }
    }
    return 0.5 * (a + b);
}

} // namespace

bool SatelliteInSky::visible() const { return sunlit && sunElevation < DARK; }

SatelliteView::SatelliteView(const SatelliteOrbit& orbit, const EarthOrientation& earth, const SkySite& site)
    : m_orbit(orbit), m_earth(earth)
{
    static const loki::math::Ellipsoid ellipsoid = loki::math::makeEllipsoid(loki::math::EllipsoidModel::GRS80);
    const double    lat = site.latitude * TO_DEG, lon = site.longitude * TO_DEG;
    const EcefPoint p   = geod2ecef({lat, lon, site.height}, ellipsoid);
    m_place             = Eigen::Vector3d(p.x, p.y, p.z);
    m_toEnu             = ecefEnuRotMat(lat, lon);
}

SatelliteInSky SatelliteView::at(const SkyTime& time) const
{
    const Eigen::Matrix3d turn      = m_toEnu * m_earth.toEarth(time);
    const Eigen::Vector3d place     = m_toEnu * m_place;
    const Eigen::Vector3d satellite = m_orbit.at(time).position;
    const Eigen::Vector3d sun       = m_earth.sun(time);
    const Eigen::Vector3d view      = turn * satellite - place;
    const Eigen::Vector3d toSun     = turn * sun - place;
    SatelliteInSky        s;
    s.time         = time;
    s.azimuth      = std::atan2(view.x(), view.y());
    if (s.azimuth < 0.0) s.azimuth += 2.0 * PI;
    s.elevation    = std::atan2(view.z(), std::hypot(view.x(), view.y()));
    s.distance     = view.norm();
    s.sunlit       = isSunlit(satellite, sun);
    s.sunElevation = std::atan2(toSun.z(), std::hypot(toSun.x(), toSun.y()));
    return s;
}

std::vector<SatellitePass> SatelliteView::passes(const SkyTime& first, const SkyTime& last, double lowest) const
{
    const double length = last.secondsSince(first);
    if (!(length > 0.0)) throw DataException("The interval for the passes must be longer than zero.");
    const OrbitElements el      = elementsFromState(m_orbit.at(first));
    const double        perigee = el.semiMajorAxis * (1.0 - el.eccentricity);
    const double        step    = std::min(LONGEST, SCAN_ANGLE * std::sqrt(perigee / EARTH_GM) * perigee);
    const auto          count   = static_cast<std::size_t>(std::ceil(length / step));
    const auto          sky     = [&](double t) { return at(first.plusSeconds(t)); };
    const auto          height  = [&](double t) { return sky(t).elevation; };
    const auto          above   = [&](double t) { return height(t) >= lowest; };

    // Samples and all the local maxima between them, so that no short pass is missed.
    struct Sample {
        double t, elevation;
    };
    std::vector<Sample> samples;
    for (std::size_t i = 0; i <= count; ++i) {
        const double t = length * static_cast<double>(i) / static_cast<double>(count);
        samples.push_back({t, height(t)});
    }
    std::vector<Sample> all;
    const double        margin = 5.0 / TO_DEG;      // the maximum is not far above the sample next to it
    for (std::size_t i = 0; i < samples.size(); ++i) {
        all.push_back(samples[i]);
        if (i == 0 || i + 1 == samples.size()) continue;
        const Sample &a = samples[i - 1], &b = samples[i], &c = samples[i + 1];
        if (b.elevation < a.elevation || b.elevation < c.elevation || b.elevation < lowest - margin) continue;
        const double t = highest(a.t, c.t, height);
        const Sample top{t, height(t)};
        if (t < b.t) all.insert(all.end() - 1, top);
        else all.push_back(top);
    }

    std::vector<SatellitePass> out;
    for (std::size_t i = 0; i < all.size(); ++i) {
        if (all[i].elevation < lowest) continue;
        std::size_t end = i, top = i;
        while (end + 1 < all.size() && all[end + 1].elevation >= lowest) ++end;
        for (std::size_t k = i; k <= end; ++k) {
            if (all[k].elevation > all[top].elevation) top = k;
        }
        SatellitePass p;
        p.risesInside     = i > 0;
        p.setsInside      = end + 1 < all.size();
        const double from = p.risesInside ? border(all[i].t, all[i - 1].t, above) : all[i].t;
        const double to   = p.setsInside ? border(all[end].t, all[end + 1].t, above) : all[end].t;
        p.rise            = sky(from);
        p.top             = sky(all[top].t);
        p.set             = sky(to);

        const auto seen = [&](double t) { return sky(t).visible(); };
        const auto part = [&](int k) { return from + (to - from) * k / TRACK_PARTS; };
        double     best = 0.0;
        int        open = -1;
        for (int k = 0; k <= TRACK_PARTS; ++k) {
            p.track.push_back(sky(part(k)));
            const bool now = p.track.back().visible();
            if (now && open < 0) open = k;
            if (open < 0 || (now && k < TRACK_PARTS)) continue;
            const double a = open == 0 ? from : border(part(open), part(open - 1), seen);
            const double b = now ? to : border(part(k - 1), part(k), seen);
            if (b - a > best) {
                best          = b - a;
                p.visibleFrom = first.plusSeconds(a);
                p.visibleTo   = first.plusSeconds(b);
            }
            open = -1;
        }
        out.push_back(std::move(p));
        i = end;
    }
    return out;
}

} // namespace loki::geodesy
