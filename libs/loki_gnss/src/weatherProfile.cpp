#include <loki/gnss/weatherProfile.hpp>

#include "csvRows.hpp"

#include <loki/core/exceptions.hpp>
#include <loki/gnss/troposphere.hpp>

#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>
#include <map>

using namespace loki;

namespace loki::gnss {

namespace {

constexpr double G0          = 9.80665;         // of the geopotential height [m/s2]
constexpr double R_DRY       = 287.058;         // [J/(kg K)]
constexpr double R_VAPOUR    = 461.522;
constexpr double EPSILON     = 0.621981;        // ratio of both gas constants
constexpr double K2_PRIME    = 22.1;            // Bevis 1992, the same as in IwvConverter [K/hPa]
constexpr double K3          = 3.776e5;         // [K2/hPa]
constexpr double LAPSE_K_M   = 0.0065;          // standard atmosphere
constexpr double TOP_OF_FITS = 10000.0;         // geopotential height [m]

/// State between the levels.
struct State {
    double pressureHpa, temperatureK, vapourHpa;
};

double vapour(double q, double pressureHpa)
{
    return q * pressureHpa / (EPSILON + (1.0 - EPSILON) * q);
}

/// Integral of 1/T over a height when T changes linearly.
double inverseTemperature(double t1, double t2, double height)
{
    const double ratio = (t2 - t1) / t1;
    constexpr double SMALL = 1.0e-6;
    return std::abs(ratio) < SMALL ? height / t1 : height * std::log1p(ratio) / (t2 - t1);
}

/// Temperature linear, pressure by the barometric formula between the levels, humidity exponential.
State stateAt(const std::vector<WeatherLevel>& levels, double heightM)
{
    const WeatherLevel& low = levels.front();
    if (heightM < low.heightM) {
        const double t = low.temperatureK + LAPSE_K_M * (low.heightM - heightM);
        const double p = low.pressureHpa
                       * std::exp(G0 / R_DRY * inverseTemperature(t, low.temperatureK, low.heightM - heightM));
        return {p, t, vapour(low.specificHumidity, p)};
    }
    auto upper = std::upper_bound(levels.begin(), levels.end(), heightM,
                                  [](double h, const WeatherLevel& l) { return h < l.heightM; });
    if (upper == levels.end()) --upper;
    const WeatherLevel &b = *upper, &a = *(upper - 1);
    const double w = (heightM - a.heightM) / (b.heightM - a.heightM);
    const double t = a.temperatureK + w * (b.temperatureK - a.temperatureK);
    const double part = inverseTemperature(a.temperatureK, t, heightM - a.heightM)
                      / inverseTemperature(a.temperatureK, b.temperatureK, b.heightM - a.heightM);
    const double p = a.pressureHpa * std::pow(b.pressureHpa / a.pressureHpa, part);
    const double qa = a.specificHumidity, qb = b.specificHumidity;
    const double q = qa > 0.0 && qb > 0.0 ? qa * std::pow(qb / qa, w) : qa + w * (qb - qa);
    return {p, t, vapour(std::max(q, 0.0), p)};
}

/// Gravity on the ellipsoid (Somigliana) and the radius in which it decreases with height.
std::pair<double, double> gravityAndRadius(double latRad)
{
    constexpr double EQUATOR = 9.7803253359, K = 0.00193185265241, E2 = 0.00669437999014;
    constexpr double A = 6378137.0, F = 1.0 / 298.257223563, M = 0.00344978650684;
    const double     s2 = std::pow(std::sin(latRad), 2);
    return {EQUATOR * (1.0 + K * s2) / std::sqrt(1.0 - E2 * s2), A / (1.0 + F + M - 2.0 * F * s2)};
}

/// Decay x with y / y0 = (P / P0)^(x + 1) in the original form, not in logarithms: the lower part matters more.
double fitDecay(const std::vector<double>& ratioP, const std::vector<double>& ratioY)
{
    // One unknown: damped Newton steps, started from the usual value of water vapour.
    constexpr double START = 3.0, SMALLEST = 0.05, LARGEST = 60.0, TOLERANCE = 1.0e-10;
    constexpr int    MAX_STEPS = 100;
    const auto       cost = [&](double x) {
        double c = 0.0;
        for (std::size_t i = 0; i < ratioP.size(); ++i) c += std::pow(std::pow(ratioP[i], x) - ratioY[i], 2);
        return c;
    };
    double x = START, c = cost(x), damping = 1.0e-3;
    for (int k = 0; k < MAX_STEPS; ++k) {
        double a = 0.0, b = 0.0;
        for (std::size_t i = 0; i < ratioP.size(); ++i) {
            const double f = std::pow(ratioP[i], x), d = f * std::log(ratioP[i]);
            a += d * d;
            b += d * (ratioY[i] - f);
        }
        if (a <= 0.0) break;
        const double next = std::clamp(x + b / (a * (1.0 + damping)), SMALLEST, LARGEST);
        const double cNext = cost(next);
        if (cNext <= c) {
            const bool done = std::abs(next - x) < TOLERANCE;
            x = next;
            c = cNext;
            damping *= 0.1;
            if (done) break;
        } else {
            damping = std::max(1.0e-3, damping) * 10.0;
        }
    }
    return x - 1.0;
}

} // namespace

WeatherProfile::WeatherProfile(const std::filesystem::path& csv)
{
    csvrows::CsvRows in(csv);
    const auto time = in.column({"time", "valid_time"});
    const auto level = in.column({"pressureLevel", "pressure_level", "level", "isobaricInhPa"});
    const auto z = in.column({"z", "geopotential"}), t = in.column({"t", "temperature"}),
               q = in.column({"q", "specific_humidity"});
    if (time < 0 || level < 0 || z < 0 || t < 0 || q < 0)
        throw ParseException("The profile of the weather model needs the columns time (or valid_time), pressureLevel, "
                             "z, t and q: " + csv.string());

    std::map<std::pair<int, long long>, WeatherEpoch> byTime;
    while (in.next()) {
        WeatherLevel l;
        l.pressureHpa      = in.number(level);
        l.heightM          = in.number(z) / G0;
        l.temperatureK     = in.number(t);
        l.specificHumidity = in.number(q);
        if (!std::isfinite(l.pressureHpa + l.heightM + l.temperatureK + l.specificHumidity)) continue;
        constexpr double P_MAX = 1100.0, T_MIN = 150.0, T_MAX = 340.0, Q_MIN = -1.0e-3, Q_MAX = 0.06;
        if (l.pressureHpa <= 0.0 || l.pressureHpa > P_MAX)
            throw DataException("Pressure of a level must be 0 to 1100 hPa" + in.where());
        if (l.temperatureK < T_MIN || l.temperatureK > T_MAX)
            throw DataException("Temperature must be 150 to 340 K" + in.where());
        if (l.specificHumidity < Q_MIN || l.specificHumidity > Q_MAX)
            throw DataException("Specific humidity must be 0 to 0.06 kg/kg" + in.where());
        l.specificHumidity = std::max(0.0, l.specificHumidity);     // models give small negative values high up
        const GpsTime when = in.time(time);
        WeatherEpoch& e    = byTime[{when.week, std::llround(when.sow)}];
        e.time             = when;
        e.levels.push_back(l);
    }
    for (auto& [key, e] : byTime) {
        std::sort(e.levels.begin(), e.levels.end(), [](const auto& a, const auto& b) { return a.heightM < b.heightM; });
        for (std::size_t i = 1; i < e.levels.size(); ++i)
            if (e.levels[i].heightM <= e.levels[i - 1].heightM || e.levels[i].pressureHpa >= e.levels[i - 1].pressureHpa)
                throw DataException("Levels are twice in the file or pressure grows with height. The file must have "
                                    "one place only: " + csv.string());
        m_epochs.push_back(std::move(e));
    }
    if (m_epochs.empty()) throw DataException("No profile in " + csv.string());
}

double geopotentialHeight(double latRad, double orthometricM)
{
    const auto [gravity, radius] = gravityAndRadius(latRad);
    return gravity / G0 * radius * orthometricM / (radius + orthometricM);
}

double weatherPressure(const WeatherEpoch& epoch, double latRad, double orthometricM)
{
    return stateAt(epoch.levels, geopotentialHeight(latRad, orthometricM)).pressureHpa;
}

WeatherColumn weatherColumn(const WeatherEpoch& epoch, double latRad, double ellipsoidalM, double geoidM)
{
    const auto&      levels     = epoch.levels;
    const double     h0         = geopotentialHeight(latRad, ellipsoidalM - geoidM);
    constexpr double DEEPEST_M  = 1000.0, NEEDED_TOP_HPA = 300.0;
    if (levels.size() < 4 || levels.back().pressureHpa > NEEDED_TOP_HPA)
        throw DataException("The profile of the weather model needs at least 4 levels and must reach 300 hPa.");
    if (h0 > levels[levels.size() - 2].heightM || h0 < levels.front().heightM - DEEPEST_M)
        throw DataException("The station is not in the heights of the weather model.");

    WeatherColumn c;
    c.time         = epoch.time;
    const State s0 = stateAt(levels, h0);
    c.pressureHpa  = s0.pressureHpa;
    c.temperatureK = s0.temperatureK;
    c.vapourHpa    = s0.vapourHpa;
    c.zhdM         = SaastamoinenModel::zhdFromPressure(c.pressureHpa, latRad, ellipsoidalM);

    // -- Integrals from the top down, in steps of about 50 m inside the layers ----------
    const auto [gravity, radius] = gravityAndRadius(latRad);
    struct Point { double heightM; State state; double zwdM; };
    std::vector<double>  nodes{h0};
    constexpr double     STEP_M = 50.0;
    for (const auto& l : levels) {
        if (l.heightM <= h0) continue;
        const double from = nodes.back();
        const int    n    = std::max(1, static_cast<int>(std::ceil((l.heightM - from) / STEP_M)));
        for (int i = 1; i <= n; ++i) nodes.push_back(from + (l.heightM - from) * i / n);
    }
    std::vector<Point> points;
    for (const double h : nodes) points.push_back({h, stateAt(levels, h), 0.0});
    double first = 0.0, second = 0.0;       // integrals of e/T and e/T^2 [hPa m / K, hPa m / K2]
    for (std::size_t i = points.size() - 1; i-- > 0;) {
        const State &a = points[i].state, &b = points[i + 1].state;
        // A metre of geopotential height is longer than a metre where gravity is weaker.
        const double middle   = 0.5 * (points[i].heightM + points[i + 1].heightM);
        const double geometric = radius * middle / (gravity / G0 * radius - middle);
        const double length   = (points[i + 1].heightM - points[i].heightM) * G0
                              / (gravity * std::pow(radius / (radius + geometric), 2));
        first += 0.5 * length * (a.vapourHpa / a.temperatureK + b.vapourHpa / b.temperatureK);
        second += 0.5 * length * (a.vapourHpa / std::pow(a.temperatureK, 2) + b.vapourHpa / std::pow(b.temperatureK, 2));
        points[i].zwdM = 1.0e-6 * (K2_PRIME * first + K3 * second);
    }
    constexpr double PA = 100.0;
    c.zwdM      = points.front().zwdM;
    c.meanTempK = second > 0.0 ? first / second : std::numeric_limits<double>::quiet_NaN();
    c.iwvKgM2   = PA * first / R_VAPOUR;

    // -- Decay with height, Dousa and Elias 2014 -------------------------------------------
    std::vector<double> pressure, water, delay;
    double              sumHH = 0.0, sumHT = 0.0;
    for (std::size_t i = 1; i < points.size() && points[i].heightM < TOP_OF_FITS; ++i) {
        pressure.push_back(points[i].state.pressureHpa / c.pressureHpa);
        water.push_back(points[i].state.vapourHpa / c.vapourHpa);
        delay.push_back(points[i].zwdM / c.zwdM);
        const double rise = points[i].heightM - h0;
        sumHH += rise * rise;
        sumHT += rise * (c.temperatureK - points[i].state.temperatureK);
    }
    if (pressure.empty() || !(c.vapourHpa > 0.0) || !(c.zwdM > 0.0)) {
        c.zwdModelM = std::numeric_limits<double>::quiet_NaN();
        return c;
    }
    constexpr double WEIGHT_OF_LAMBDA = 0.645;      // eq. 18 on the ground
    c.decay.lapseKm  = sumHT / sumHH;
    c.decay.lambda   = fitDecay(pressure, water);
    c.decay.gamma    = fitDecay(pressure, delay);
    c.decay.combined = WEIGHT_OF_LAMBDA * c.decay.lambda + (1.0 - WEIGHT_OF_LAMBDA) * c.decay.gamma;
    c.zwdModelM      = askneNordiusZwd(c.vapourHpa, c.temperatureK, c.decay.lapseKm, c.decay.combined);
    return c;
}

double askneNordiusZwd(double vapourHpa, double temperatureK, double lapseKm, double decay)
{
    constexpr double GRAVITY_OF_COLUMN = 9.784;     // mean over the column [m/s2]
    const double     scale    = (decay + 1.0) * GRAVITY_OF_COLUMN;
    const double     meanTemp = temperatureK * (1.0 - R_DRY * lapseKm / scale);
    return 1.0e-6 * (K2_PRIME + K3 / meanTemp) * R_DRY / scale * vapourHpa;
}

double zwdAtPressure(double zwdM, double pressureHpa, double newPressureHpa, double gamma)
{
    return zwdM * std::pow(newPressureHpa / pressureHpa, gamma + 1.0);
}

} // namespace loki::gnss
