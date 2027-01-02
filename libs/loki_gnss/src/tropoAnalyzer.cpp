#include <loki/gnss/tropoAnalyzer.hpp>

#include <loki/core/exceptions.hpp>
#include <loki/core/logger.hpp>
#include <loki/geodesy/coordTransform.hpp>
#include <loki/gnss/troposphere.hpp>
#include <loki/math/ellipsoid.hpp>

#include <algorithm>
#include <cmath>
#include <functional>
#include <map>
#include <numbers>

using namespace loki;

namespace loki::gnss {

namespace {

TropoAgreement agreement(const std::vector<TropoReferenceEpoch>& differences,
                         const std::function<double(const TropoReferenceEpoch&)>& value)
{
    TropoAgreement a;
    double         sum = 0.0, squares = 0.0;
    for (const auto& d : differences) {
        const double x = value(d);
        if (!std::isfinite(x)) continue;
        ++a.n;
        sum += x;
        squares += x * x;
        a.largest = std::max(a.largest, std::abs(x));
    }
    if (a.n == 0) return a;
    const auto n = static_cast<double>(a.n);
    a.mean = sum / n;
    if (a.n > 1) a.std = std::sqrt(std::max(0.0, (squares - n * a.mean * a.mean) / (n - 1.0)));
    return a;
}

/// Usual step of the epochs; the header may not have it or may be wrong.
double epochStep(const ObsFile& obs)
{
    std::vector<double> steps;
    for (std::size_t i = 1; i < obs.epochs.size(); ++i)
        steps.push_back(obs.epochs[i].time.totalSeconds() - obs.epochs[i - 1].time.totalSeconds());
    if (steps.empty()) return obs.interval;
    const auto middle = steps.begin() + static_cast<std::ptrdiff_t>(steps.size() / 2);
    std::nth_element(steps.begin(), middle, steps.end());
    return *middle;
}

double dayOfYear(const GpsTime& t)
{
    constexpr double  DAY_S = 86400.0;
    const ProductDate date  = ProductDate::fromGpsDayNumber(ProductDate::gpsDayNumber(t.week, t.sow));
    return date.doy + std::fmod(t.sow, DAY_S) / DAY_S;
}

} // namespace

std::vector<TropoInterval> meanTroposphere(const std::vector<PppResult>& epochs, double epochStepS,
                                           double intervalMin)
{
    const double                                       lengthS = 60.0 * intervalMin;
    constexpr double                                   DAY_S   = 86400.0;
    std::map<std::pair<long long, long long>, std::vector<const PppResult*>> parts;     // by day and interval
    for (const auto& e : epochs) {
        if (!e.valid) continue;
        const double t = e.time.totalSeconds(), day = std::floor(t / DAY_S);
        parts[{static_cast<long long>(day), static_cast<long long>(std::floor((t - day * DAY_S) / lengthS))}].push_back(&e);
    }
    std::vector<TropoInterval> out;
    for (const auto& [key, list] : parts) {
        const double start  = static_cast<double>(key.second) * lengthS;
        const double length = std::min(lengthS, DAY_S - start);
        const auto   n      = static_cast<double>(list.size());
        if (n * epochStepS < 0.5 * length) continue;
        TropoInterval i;
        i.time.week = static_cast<int>(key.first / 7);
        i.time.sow  = static_cast<double>(key.first % 7) * DAY_S + start + 0.5 * length;
        i.nEpochs   = list.size();
        for (const PppResult* e : list) {
            i.ztdM += e->ztdTotalM / n;
            i.sigmaZtdM += e->sigmaZtdM / n;            // errors of epochs are the same, no gain of the mean
            i.gradientM += e->gradientM / n;
            i.sigmaGradientM += e->sigmaGradientM / n;
            i.meanSatellites += e->nSats / n;
        }
        for (const PppResult* e : list) i.scatterM += std::pow(e->ztdTotalM - i.ztdM, 2) / std::max(1.0, n - 1.0);
        i.scatterM = std::sqrt(i.scatterM);
        out.push_back(i);
    }
    return out;
}

TropoComparison compareTroposphere(const std::vector<TropoInterval>& intervals, TropoReference reference)
{
    constexpr double MAX_GAP_S = 2.0 * 3600.0;
    TropoComparison  c;
    c.reference = std::move(reference);
    for (const auto& i : intervals) {
        const TropoReferenceEpoch r = c.reference.at(i.time, MAX_GAP_S);
        if (!std::isfinite(r.ztdM)) continue;
        TropoReferenceEpoch d;
        d.time           = i.time;
        d.ztdM           = i.ztdM - r.ztdM;
        d.gradientNorthM = i.gradientM(0) - r.gradientNorthM;
        d.gradientEastM  = i.gradientM(1) - r.gradientEastM;
        d.iwvKgM2        = i.iwvKgM2 - r.iwvKgM2;
        d.meanTempK      = i.meanTempK - r.meanTempK;
        c.differences.push_back(d);
    }
    c.ztdM           = agreement(c.differences, [](const auto& d) { return d.ztdM; });
    c.gradientNorthM = agreement(c.differences, [](const auto& d) { return d.gradientNorthM; });
    c.gradientEastM  = agreement(c.differences, [](const auto& d) { return d.gradientEastM; });
    c.iwvKgM2        = agreement(c.differences, [](const auto& d) { return d.iwvKgM2; });
    return c;
}

TropoAnalyzer::TropoAnalyzer(const TropoAppConfig& cfg) : m_cfg(cfg) {}

std::vector<WeatherColumn> TropoAnalyzer::_columns(const WeatherProfile& era5, double latRad, double heightM,
                                                   const TropoFindings& f) const
{
    std::vector<WeatherColumn> out;
    for (const auto& e : era5.epochs()) out.push_back(weatherColumn(e, latRad, heightM, f.geoidM));
    return out;
}

void TropoAnalyzer::_addWater(TropoFindings& f, const MeteoSeries& meteo, double riseM, const MeteoSeries* era5) const
{
    const auto any = [&meteo](auto member) {
        return std::any_of(meteo.epochs().begin(), meteo.epochs().end(),
                           [member](const auto& e) { return std::isfinite(e.*member); });
    };
    const bool hasMean = any(&MeteoEpoch::meanTempK), hasTemperature = any(&MeteoEpoch::temperatureK);
    if (!hasMean && era5 == nullptr && !hasTemperature && !f.usual)
        throw DataException("The file with pressure has no temperature and the grid of the model GPT3 is missing. "
                            "Add the column temperature_c, or run cmake again with an internet connection.");
    f.meanTemperatureSource = era5 != nullptr && (era5 == &meteo || !hasMean) ? "weather model ERA5"
                            : hasMean ? "column mean_temperature_k"
                            : hasTemperature ? "from the temperature, Bevis 1992" : "model GPT3";

    std::size_t missing = 0;
    for (auto& i : f.intervals) {
        const MeteoEpoch m = meteo.at(i.time);
        if (!std::isfinite(m.pressureHpa)) {
            ++missing;
            continue;
        }
        i.temperatureK = std::isfinite(m.temperatureK) ? m.temperatureK
                       : f.usual ? f.usual->temperatureK : std::numeric_limits<double>::quiet_NaN();
        constexpr double STANDARD_TEMPERATURE_K = 288.15;       // enough to move the pressure by a few metres
        i.pressureHpa = pressureAtHeight(m.pressureHpa,
                                         std::isfinite(i.temperatureK) ? i.temperatureK : STANDARD_TEMPERATURE_K, riseM);
        if (hasMean) i.meanTempK = m.meanTempK;
        else if (era5 != nullptr) i.meanTempK = era5->at(i.time).meanTempK;
        else if (hasTemperature) i.meanTempK = IwvConverter::surfaceTempToMeanTemp(m.temperatureK);
        else i.meanTempK = f.usual->meanTempK;
        i.zhdM = SaastamoinenModel::zhdFromPressure(i.pressureHpa, f.latitudeRad, f.heightM);
        i.zwdM = i.ztdM - i.zhdM;
        if (std::isfinite(i.meanTempK)) i.iwvKgM2 = IwvConverter::zwdToIwv(i.zwdM, i.meanTempK);
    }
    if (missing > 0)
        LOKI_WARNING("No pressure for " + std::to_string(missing) + " of " + std::to_string(f.intervals.size())
                     + " intervals: the file does not cover them or has a gap over 6 hours. Its times must be UTC.");
}

void TropoAnalyzer::_compareWeather(TropoFindings& f, const std::vector<WeatherColumn>& columns,
                                    const MeteoSeries& meteo, double riseM) const
{
    constexpr double MINUTE_S = 60.0, LEAST_PART = 0.25, STANDARD_TEMPERATURE_K = 288.15;
    const double     halfS = 0.5 * MINUTE_S * m_cfg.tropo.intervalMin;
    const double     first = f.epochs.front().time.totalSeconds(), last = f.epochs.back().time.totalSeconds();
    const double     stepS = f.epochs.size() > 1 ? (last - first) / static_cast<double>(f.epochs.size() - 1) : 1.0;
    std::vector<TropoReferenceEpoch> differences, wet;
    for (const auto& c : columns) {
        const double t = c.time.totalSeconds();
        if (t < first - halfS || t > last + halfS) continue;
        TropoWeather w;
        w.model = c;
        double      sum = 0.0;
        std::size_t n   = 0;
        for (const auto& e : f.epochs) {
            if (!e.valid || std::abs(e.time.totalSeconds() - t) > halfS) continue;
            sum += e.ztdTotalM;
            ++n;
        }
        if (static_cast<double>(n) * stepS >= LEAST_PART * 2.0 * halfS) {
            w.ztdM             = sum / static_cast<double>(n);
            const MeteoEpoch m = meteo.at(c.time);
            const double     p = pressureAtHeight(m.pressureHpa, std::isfinite(m.temperatureK) ? m.temperatureK
                                                  : STANDARD_TEMPERATURE_K, riseM);
            w.iwvKgM2 = IwvConverter::zwdToIwv(w.ztdM - SaastamoinenModel::zhdFromPressure(p, f.latitudeRad, f.heightM),
                                               c.meanTempK);
        }
        TropoReferenceEpoch d, model;
        d.ztdM     = w.ztdM - w.modelZtdM();
        d.iwvKgM2  = w.iwvKgM2 - c.iwvKgM2;
        model.ztdM = c.zwdModelM - c.zwdM;
        differences.push_back(d);
        wet.push_back(model);
        f.weather.push_back(w);
    }
    f.weatherZtdM    = agreement(differences, [](const auto& d) { return d.ztdM; });
    f.weatherIwvKgM2 = agreement(differences, [](const auto& d) { return d.iwvKgM2; });
    f.wetModelM      = agreement(wet, [](const auto& d) { return d.ztdM; });
}

TropoFindings TropoAnalyzer::run(TropoInputs in) const
{
    if (in.obs == nullptr || in.obs->epochs.empty()) throw DataException("No observations for the troposphere.");
    TropoFindings    f;
    const ObsFile&   obs   = *in.obs;
    const auto       wgs84 = loki::math::makeEllipsoid(loki::math::EllipsoidModel::WGS84);
    PppSolverConfig  cfg   = pppSolverConfig(m_cfg.gnss, in.products);

    // -- PPP: the whole session together, the troposphere changes slowly ------------
    const auto perSecond = [](double mmPerSqrtHour) {
        constexpr double HOUR_S = 3600.0;
        return std::pow(mmPerSqrtHour / 1000.0, 2) / HOUR_S;
    };
    cfg.smoothed                  = true;
    cfg.filter.qPos               = 0.0;
    cfg.filter.sigmaZtdConstraint = 0.0;        // the start value only enters once, by its variance
    cfg.filter.qZtd               = perSecond(m_cfg.tropo.zenithNoiseMm);
    cfg.filter.gradients          = m_cfg.tropo.gradients;
    cfg.filter.qGrad              = perSecond(m_cfg.tropo.gradientNoiseMm);

    // -- Usual weather for the start values -------------------------------------------
    constexpr double RAD   = std::numbers::pi / 180.0;
    const auto       start = loki::geodesy::ecef2geod({obs.receiver.approxX, obs.receiver.approxY, obs.receiver.approxZ}, wgs84);
    const GpsTime middle = obs.epochs[obs.epochs.size() / 2].time;
    std::optional<Gpt3> model;
    try {
        model   = Gpt3::fromGrids();
        f.usual = model->at(start.lat * RAD, start.lon * RAD, start.h, dayOfYear(middle));
        f.priorPressureHpa = f.usual->pressureHpa;
        f.pressureSource   = "GPT3";
    } catch (const FileNotFoundException& ex) {
        LOKI_WARNING(std::string("Without the model GPT3, standard atmosphere is used. ") + ex.what());
    }
    std::optional<MeteoSeries> fromEra5;
    std::vector<WeatherColumn> columns;
    const auto                 useEra5 = [&](double latRad, double heightM) {
        columns = _columns(*in.era5, latRad, heightM, f);
        std::vector<MeteoEpoch> values;
        for (const auto& c : columns) values.push_back({c.time, c.pressureHpa, c.temperatureK, c.meanTempK});
        fromEra5.emplace(std::move(values));
    };
    if (in.era5) {
        if (!m_cfg.tropo.era5.geoidM && !f.usual)
            throw DataException("The heights of ERA5 need the geoid: set tropo.era5.geoid_m, or run cmake again with "
                                "an internet connection to get the grid of GPT3.");
        f.geoidM = m_cfg.tropo.era5.geoidM ? *m_cfg.tropo.era5.geoidM : f.usual->undulationM;
        useEra5(start.lat * RAD, start.h);
    }
    // A measured pressure goes first, the weather model is used without it.
    const double rise  = in.meteo ? m_cfg.tropo.meteo.antennaAboveM : 0.0;
    const auto   meteo = [&]() -> const MeteoSeries* {
        return in.meteo ? &*in.meteo : fromEra5 ? &*fromEra5 : nullptr;
    };
    if (meteo() != nullptr) {
        const MeteoEpoch m = meteo()->at(middle);
        if (std::isfinite(m.pressureHpa)) {
            constexpr double STANDARD_TEMPERATURE_K = 288.15;
            f.priorPressureHpa = pressureAtHeight(m.pressureHpa, std::isfinite(m.temperatureK) ? m.temperatureK
                                                  : STANDARD_TEMPERATURE_K, rise);
            f.pressureSource = in.meteo ? "file with pressure" : "ERA5";
        }
    }
    cfg.pressureHpa = f.priorPressureHpa;

    const PppSolver solver(cfg, in.products.orbit, in.products.osb, in.products.antex);
    f.epochs = solver.solveAll(obs, {}, m_cfg.gnss);
    std::size_t valid = 0;
    for (const auto& e : f.epochs) {
        if (!e.valid) continue;
        ++valid;
        f.markerEcefM += Eigen::Vector3d{e.x, e.y, e.z};
    }
    if (valid == 0)
        throw DataException("PPP gave no result. The satellites in OBS, SP3 and CLK must be of the same day.");
    f.markerEcefM /= static_cast<double>(valid);
    const auto place = loki::geodesy::ecef2geod({f.markerEcefM.x(), f.markerEcefM.y(), f.markerEcefM.z()}, wgs84);
    f.latitudeRad  = place.lat * RAD;
    f.longitudeRad = place.lon * RAD;
    f.heightM      = place.h;
    if (model) f.usual = model->at(f.latitudeRad, f.longitudeRad, f.heightM, dayOfYear(middle));

    // -- Means, water vapour and the official solutions ---------------------------------
    f.intervals = meanTroposphere(f.epochs, epochStep(obs), m_cfg.tropo.intervalMin);
    if (f.intervals.empty())
        throw DataException("The observations are shorter than half of tropo.interval_min.");
    if (in.era5) useEra5(f.latitudeRad, f.heightM);
    if (meteo() != nullptr) _addWater(f, *meteo(), rise, fromEra5 ? &*fromEra5 : nullptr);
    else LOKI_INFO("No pressure (tropo.meteo.file or tropo.era5), water vapour is not computed.");
    if (in.era5) _compareWeather(f, columns, *meteo(), rise);
    for (auto& r : in.references) {
        TropoComparison c = compareTroposphere(f.intervals, r);
        if (c.differences.empty())
            LOKI_WARNING(r.solution + " has " + r.station + ", but not in the time of the observations.");
        else
            f.comparisons.push_back(std::move(c));
    }
    _writeProtocol(in, f);
    _writeTables(f);
    return f;
}

} // namespace loki::gnss
