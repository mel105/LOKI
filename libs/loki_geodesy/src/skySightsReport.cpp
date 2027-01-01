/**
 * @file skySightsReport.cpp
 * @brief Protocols and CSV files of the measurements of the Sun.
 */
#include <loki/geodesy/skyAnalyzer.hpp>

#include "skyProtocol.hpp"

#include <loki/geodesy/geodesicLine.hpp>
#include <loki/io/csvTable.hpp>
#include <loki/math/errorEllipse.hpp>

#include <algorithm>
#include <cmath>
#include <functional>

using namespace loki;
using namespace loki::geodesyreport;
using namespace loki::geodesy::skyreport;

namespace loki::geodesy {

namespace {

constexpr double CONFIDENCE = 0.95;

/// "123 45 07.3" for an angle [rad].
std::string dmsText(double angle, int decimals)
{
    const double unit  = std::pow(10.0, decimals);
    const double total = std::round(std::abs(angle) * TO_ARCSEC * unit) / unit;
    const int    d     = static_cast<int>(total / 3600.0);
    const int    m     = static_cast<int>((total - 3600.0 * d) / 60.0);
    const double s     = std::max(0.0, total - 3600.0 * d - 60.0 * m);
    const auto   two   = [](const std::string& x, std::size_t width) {
        return std::string(x.size() < width ? width - x.size() : 0, '0') + x;
    };
    const std::size_t width = decimals > 0 ? static_cast<std::size_t>(3 + decimals) : 2;
    return (angle < 0.0 ? "-" : "") + std::to_string(d) + " " + two(std::to_string(m), 2) + " "
           + two(fixed(s, decimals), width);
}

std::string seconds(double rad, int decimals = 1) { return fixed(rad * TO_ARCSEC, decimals); }

std::string edgeText(const SunSight& s, bool azimuth)
{
    if (s.edge == 0) return "centre";
    return s.edge < 0 ? (azimuth ? "left" : "lower") : (azimuth ? "right" : "upper");
}

std::string testText(const SightResidual& r)
{
    return !r.used ? "left out" : std::isnan(r.pValue) ? "not checked" : "ok";
}

bool allKnown(const std::vector<SunSight>& sights)
{
    return std::all_of(sights.begin(), sights.end(), [](const SunSight& s) { return s.time.ut1Known(); });
}

/// Facts about the measurement common to both tasks.
void writeInput(Protocol& p, const SkyConfig& c, const std::vector<SunSight>& sights, const SightAdjustment& a,
                bool faces)
{
    const SkySightsConfig& s    = c.sights;
    const auto             used = std::count_if(a.sights.begin(), a.sights.end(),
                                                [](const SightResidual& r) { return r.used; });
    p.fact("Input", s.file + ", " + std::to_string(sights.size()) + " sights, " + std::to_string(used) + " used");
    p.fact("Local time", c.timeZone);
    p.fact("Watch", "correction " + fixed(s.clockCorrectionS, 2) + " s, its error " + fixed(s.sigmaClockS, 2)
                        + " s, random error of a time " + fixed(s.sigmaTimeS, 2) + " s");
    p.fact("UT1", ut1Text(c, allKnown(sights)));
    p.fact("Instrument", "reading " + fixed(s.sigmaReadingArcsec, 1) + "\", tilt of the vertical axis "
                             + fixed(s.sigmaLevelArcsec, 1) + "\""
                             + (faces ? std::string(", both faces") : ", one face, its error "
                                + fixed(s.sigmaInstrumentArcsec, 1) + "\""));
}

/// How the sights agree with each other.
void writeAgreement(Protocol& p, const SightAdjustment& a, double significance)
{
    p.line("\nAGREEMENT OF THE SIGHTS\n");
    p.fact("Redundant sights", std::to_string(a.dof));
    if (a.dof < 1) {
        p.line("  Nothing checks the result, a gross error would not be found.");
        return;
    }
    p.fact("v'Pv", fixed(a.vTPv, 2) + ", expected about " + std::to_string(a.dof) + ", p-value " + fixed(a.pValue, 3));
    if (a.varianceFactor > 1.0) {
        p.line("  The sights differ more than their accuracy allows. The accuracy of the result is multiplied by "
               + fixed(std::sqrt(a.varianceFactor), 2) + ".");
    } else {
        p.line("  The differences agree with the accuracy from the config (level " + fixed(significance, 3) + ").");
    }
}

/// Columns of a CSV file with one value for every sight.
class SightTable {
public:
    SightTable(const std::vector<SunSight>& sights, const SightAdjustment& a, const TimeZone& zone, bool azimuth)
        : m_sights(sights), m_adjustment(a)
    {
        std::vector<std::string> time, edge, test;
        for (std::size_t i = 0; i < sights.size(); ++i) {
            time.push_back(zone.text(sights[i].time, 1));
            edge.push_back(edgeText(sights[i], azimuth));
            test.push_back(testText(a.sights[i]));
        }
        table.addText("local", time);
        add("mjd_local", [&](const SunSight& s, const SightResidual&) {
            constexpr double DAY = 86400.0;
            return mjdUtc(s.time) + zone.offset(s.time) / DAY;
        });
        add("face", [](const SunSight& s, const SightResidual&) { return s.face; });
        table.addText("edge", edge);
        table.addText("test", test);
        add("sun_azimuth_deg", [](const SunSight&, const SightResidual& r) { return r.sun.azimuth * TO_DEG; });
        add("sun_elevation_deg", [](const SunSight&, const SightResidual& r) { return r.sun.elevation * TO_DEG; });
        add("correction_arcsec", [](const SunSight&, const SightResidual& r) { return r.correction * TO_ARCSEC; });
        add("sigma_arcsec", [](const SunSight&, const SightResidual& r) { return r.sigma * TO_ARCSEC; });
        add("p_value", [](const SunSight&, const SightResidual& r) { return r.pValue; });
    }

    void add(const std::string& name, const std::function<double(const SunSight&, const SightResidual&)>& value)
    {
        std::vector<double> column;
        for (std::size_t i = 0; i < m_sights.size(); ++i) column.push_back(value(m_sights[i], m_adjustment.sights[i]));
        table.add(name, column);
    }

    loki::io::CsvTable table;

private:
    const std::vector<SunSight>& m_sights;
    const SightAdjustment&       m_adjustment;
};

} // namespace

// ---- task azimuth ----------------------------------------------------------------------

void SkyAnalyzer::_writeAzimuth(const std::vector<SunSight>& sights, const TargetAzimuth& r) const
{
    constexpr double       TO_GON  = 400.0 / 360.0;
    const SkyConfig&       c       = m_cfg.sky;
    const SightAdjustment& a       = r.adjustment;
    const std::string      dataset = _dataset(c.sights.file);
    {
        Protocol p(m_cfg.protocolsDir, "sky", dataset, "AZIMUTH OF A TARGET FROM THE SUN");
        p.fact("Place", siteText(c.site) + ", accuracy " + fixed(c.sights.sigmaSiteM, 1) + " m");
        writeInput(p, c, sights, a, a.instrument.has_value());

        p.line("\nRESULT\n");
        p.fact("Azimuth", dmsText(r.azimuth, 1) + " = " + fixed(r.azimuth * TO_DEG, 5) + " deg = "
                              + fixed(r.azimuth * TO_DEG * TO_GON, 5) + " gon, from the north clockwise");
        p.fact("Standard deviation", seconds(r.sigma) + "\" = " + fixed(r.sigma * TO_DEG * TO_GON * 1000.0, 2) + " mgon");
        p.fact("  random errors", seconds(r.randomSigma) + "\", this part falls with more sights");
        p.fact("  common errors", seconds(std::sqrt(std::max(0.0, r.sigma * r.sigma - r.randomSigma * r.randomSigma)))
                                      + "\", watch, tilt, axes, place; more sights do not help");
        if (a.instrument) {
            p.fact("Error of the axes", seconds(*a.instrument) + "\" +- " + seconds(a.instrumentSigma)
                                            + "\", from both faces, multiplied by the tangent of the elevation");
        }
        writeAgreement(p, a, c.sights.significance);

        p.line("\nSIGHTS");
        p.line("  Azimuth of the target = azimuth of the seen edge of the Sun + reading to the target - reading to the Sun.\n");
        p.head({{"local time", 22}, {"face", 5}, {"edge", 7}, {"Sun azimuth [deg]", 18}, {"elevation [deg]", 16},
                {"target [deg]", 14}, {"correction [\"]", 15}, {"sigma [\"]", 10}, {"test", 11}});
        for (std::size_t i = 0; i < sights.size(); ++i) {
            const SightResidual& s = a.sights[i];
            p.row({m_zone.text(sights[i].time, 1), std::to_string(sights[i].face), edgeText(sights[i], true),
                   fixed(s.sun.azimuth * TO_DEG, 5), fixed(s.sun.elevation * TO_DEG, 5), fixed(s.observed * TO_DEG, 5),
                   seconds(s.correction), seconds(s.sigma), testText(s)});
        }
        p.line("\n  The azimuth belongs to the plumb line. It differs from the azimuth computed from coordinates by the");
        p.line("  deflection of the vertical, usually a few arcsec. A bearing in a map differs by the convergence of meridians.");
    }
    SightTable t(sights, a, m_zone, true);
    t.add("target_deg", [](const SunSight&, const SightResidual& s) { return s.observed * TO_DEG; });
    t.table.add("azimuth_deg", r.azimuth * TO_DEG);
    t.table.add("azimuth_sigma_arcsec", r.sigma * TO_ARCSEC);
    t.table.add("azimuth_random_arcsec", r.randomSigma * TO_ARCSEC);
    if (a.instrument) {
        t.table.add("axes_arcsec", *a.instrument * TO_ARCSEC);
        t.table.add("axes_sigma_arcsec", a.instrumentSigma * TO_ARCSEC);
    }
    t.table.write(m_cfg.csvDir / ("sky_" + dataset + "_azimuth.csv"));
}

// ---- task position ---------------------------------------------------------------------

void SkyAnalyzer::_writePosition(const std::vector<SunSight>& sights, const SunFix& r) const
{
    const SkyConfig&         c         = m_cfg.sky;
    const SightAdjustment&   a         = r.adjustment;
    const std::string        dataset   = _dataset(c.sights.file);
    const SkySite            expected  = siteOf(c.site);
    const math::Ellipsoid    ellipsoid = math::makeEllipsoid(math::EllipsoidModel::GRS80);
    const math::ErrorEllipse ellipse   = math::errorEllipse(r.covariance);
    const double             scale     = math::confidenceScale(CONFIDENCE, 2);
    const double             sigmaN = std::sqrt(r.covariance(0, 0)), sigmaE = std::sqrt(r.covariance(1, 1));
    const auto               from   = [&](const SkySite& s) {
        return geodesicInverse(expected.latitude * TO_DEG, expected.longitude * TO_DEG, s.latitude * TO_DEG,
                               s.longitude * TO_DEG, ellipsoid);
    };
    const GeodesicResult shift = from(r.site);
    const double         north = shift.distance * std::cos(shift.azimuthFwd / TO_DEG);
    const double         east  = shift.distance * std::sin(shift.azimuthFwd / TO_DEG);
    {
        constexpr double M_IN_KM = 1000.0;
        Protocol p(m_cfg.protocolsDir, "sky", dataset, "LATITUDE AND LONGITUDE FROM THE SUN");
        writeInput(p, c, sights, a, a.instrument.has_value());
        p.fact("Refraction", "air " + (c.atmosphere.pressureHpa > 0.0 ? fixed(c.atmosphere.pressureHpa, 1) + " hPa"
                                                                     : std::string("with the standard pressure"))
                                 + ", " + fixed(c.atmosphere.temperatureC, 1) + " C; its error "
                                 + fixed(100.0 * c.sights.refractionError, 1) + " %");

        p.line("\nRESULT\n");
        p.fact("Latitude", dmsText(r.site.latitude, 1) + " = " + fixed(r.site.latitude * TO_DEG, 6) + " deg, +- "
                               + fixed(sigmaN, 0) + " m");
        p.fact("Longitude", dmsText(r.site.longitude, 1) + " = " + fixed(r.site.longitude * TO_DEG, 6) + " deg, +- "
                                + fixed(sigmaE, 0) + " m");
        p.fact("  random errors", fixed(std::sqrt(r.randomCovariance(0, 0)), 0) + " m and "
                                      + fixed(std::sqrt(r.randomCovariance(1, 1)), 0)
                                      + " m, this part falls with more sights");
        p.fact("Ellipse, 95 %", "half axes " + fixed(scale * ellipse.a, 0) + " m and " + fixed(scale * ellipse.b, 0)
                                    + " m, the longer one in the azimuth "
                                    + fixed(std::fmod(ellipse.angleRad * TO_DEG + 180.0, 180.0), 0) + " deg");
        if (a.instrument) {
            p.fact("Index error", seconds(*a.instrument) + "\" +- " + seconds(a.instrumentSigma) + "\", from both faces");
        }
        p.fact("From sky.site", fixed(shift.distance / M_IN_KM, 3) + " km, " + fixed(north, 0) + " m to the north and "
                                    + fixed(east, 0) + " m to the east of " + c.site.name);
        if (r.other) {
            p.line("\n  WARNING: another place fits the sights too: latitude " + fixed(r.other->latitude * TO_DEG, 4)
                   + ", longitude " + fixed(r.other->longitude * TO_DEG, 4) + " deg, "
                   + fixed(from(*r.other).distance / M_IN_KM, 0) + " km");
            p.line("  from sky.site. The nearer one was taken. More sights in other directions of the Sun decide.");
        }
        writeAgreement(p, a, c.sights.significance);

        p.line("\nSIGHTS");
        p.line("  Measured: elevation of the centre of the Sun without the refraction.\n");
        p.head({{"local time", 22}, {"face", 5}, {"edge", 7}, {"Sun azimuth [deg]", 18}, {"measured [deg]", 15},
                {"refraction [\"]", 15}, {"correction [\"]", 15}, {"sigma [\"]", 10}, {"test", 11}});
        for (std::size_t i = 0; i < sights.size(); ++i) {
            const SightResidual& s = a.sights[i];
            p.row({m_zone.text(sights[i].time, 1), std::to_string(sights[i].face), edgeText(sights[i], false),
                   fixed(s.sun.azimuth * TO_DEG, 5), fixed(s.observed * TO_DEG, 5), seconds(s.refraction),
                   seconds(s.correction), seconds(s.sigma), testText(s)});
        }
        p.line("\n  One second of time moves the longitude by 15 arcsec (305 m in the latitude of 49 deg), one arcsec of the");
        p.line("  elevation moves the place by 31 m. The result belongs to the plumb line: the deflection of the vertical,");
        p.line("  usually a few arcsec, makes it differ from GNSS by up to a few hundred metres.");
    }
    SightTable t(sights, a, m_zone, false);
    t.add("measured_deg", [](const SunSight&, const SightResidual& s) { return s.observed * TO_DEG; });
    t.add("refraction_arcsec", [](const SunSight&, const SightResidual& s) { return s.refraction * TO_ARCSEC; });
    t.table.add("latitude_deg", r.site.latitude * TO_DEG);
    t.table.add("longitude_deg", r.site.longitude * TO_DEG);
    t.table.add("sigma_north_m", sigmaN);
    t.table.add("sigma_east_m", sigmaE);
    t.table.add("correlation", r.covariance(0, 1) / (sigmaN * sigmaE));
    t.table.addText("site", {c.site.name});
    t.table.add("site_north_m", -north);
    t.table.add("site_east_m", -east);
    if (a.instrument) {
        t.table.add("index_arcsec", *a.instrument * TO_ARCSEC);
        t.table.add("index_sigma_arcsec", a.instrumentSigma * TO_ARCSEC);
    }
    t.table.write(m_cfg.csvDir / ("sky_" + dataset + "_position.csv"));
}

} // namespace loki::geodesy
