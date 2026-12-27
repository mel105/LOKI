#include <loki/geodesy/plotGeodesy.hpp>
#include <loki/core/logger.hpp>
#include <loki/io/gnuplot.hpp>

#include <filesystem>
#include <iomanip>
#include <sstream>
#include <string>
#include <vector>

using namespace loki::geodesy;

// ---------------------------------------------------------------------------
// File-scope helpers
// ---------------------------------------------------------------------------

namespace {

// Forward-slash path for gnuplot on Windows
std::string fwdSlash(const std::string& p)
{
    std::string r = p;
    for (char& c : r) if (c == '\\') c = '/';
    return r;
}

// Format a double with enough precision for gnuplot data blocks.
// Uses scientific notation to avoid truncation of small values.
std::string fmt(double v)
{
    std::ostringstream oss;
    oss << std::scientific << std::setprecision(10) << v;
    return oss.str();
}

} // anonymous namespace

// ---------------------------------------------------------------------------
// Constructor
// ---------------------------------------------------------------------------

PlotGeodesy::PlotGeodesy(const loki::GeodesyAppConfig& cfg, const std::string& datasetId)
    : m_datasetId(datasetId)
    , m_outDir(cfg.imgDir.string())
{
    std::filesystem::create_directories(m_outDir);
}

// ---------------------------------------------------------------------------
// outPath
// ---------------------------------------------------------------------------

std::string PlotGeodesy::outPath(const std::string& tag,
                                  const std::string& suffix) const
{
    return m_outDir + "/geodesy_" + m_datasetId + "_" + tag + "_" + suffix + ".png";
}

// ---------------------------------------------------------------------------
// plotDistances
// ---------------------------------------------------------------------------

void PlotGeodesy::plotDistances(const std::vector<GeodLineResult>& lines) const
{
    if (lines.empty()) return;

    std::string pngPath = fwdSlash(outPath("pairs", "distances"));

    loki::Gnuplot gp;
    gp("set terminal pngcairo noenhanced font 'Sans,12' size 900,500");
    gp("set output '" + pngPath + "'");
    gp("set title 'Geodesic distances between consecutive points'");
    gp("set xlabel 'Point pair index'");
    gp("set ylabel 'Distance [m]'");
    gp("set style data histograms");
    gp("set style fill solid 0.7 border -1");
    gp("set boxwidth 0.6");
    gp("set grid ytics");
    gp("set key off");

    std::ostringstream ds;
    ds << "$dist << EOD\n";
    for (std::size_t i = 0; i < lines.size(); ++i)
        ds << i << " " << fmt(lines[i].geodesic.distance) << "\n";
    ds << "EOD";

    gp(ds.str());
    gp("plot $dist using 1:2 with boxes lc rgb '#0055aa'");

    LOKI_INFO("PlotGeodesy: wrote " + pngPath);
}
