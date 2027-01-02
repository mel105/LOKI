#include <loki/gnss/antexParser.hpp>
#include <loki/core/exceptions.hpp>
#include <loki/gnss/signalBands.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <string>

using namespace loki;
using namespace loki::gnss;

// =============================================================================
//  Offsets of the phase centre
// =============================================================================

std::optional<Eigen::Vector3d> loki::gnss::ionosphereFreeOffset(const AntennaCalib& cal, GnssSystem system)
{
    constexpr double MM = 1.0e-3;
    const char       first  = system == GnssSystem::BEIDOU ? '2' : '1';
    const char       second = system == GnssSystem::BEIDOU ? '6' : system == GnssSystem::GALILEO ? '5' : '2';
    const auto find = [&](char band) -> const AntennaFreq* {
        const std::string label{systemLetter(system), '0', band};
        for (const AntennaFreq& f : cal.freqs)
            if (f.obsCode == label) return &f;
        return nullptr;
    };
    const AntennaFreq* a = find(first);
    const AntennaFreq* b = find(second);
    if (a == nullptr || b == nullptr) return std::nullopt;
    const double f1 = bandFrequency(system, first), f2 = bandFrequency(system, second);
    const double d  = f1 * f1 - f2 * f2;
    return MM * (f1 * f1 / d * Eigen::Vector3d(a->pcoN, a->pcoE, a->pcoU)
                 - f2 * f2 / d * Eigen::Vector3d(b->pcoN, b->pcoE, b->pcoU));
}

Eigen::Matrix3d loki::gnss::satelliteAxes(const Eigen::Vector3d& satellite, const Eigen::Vector3d& sun)
{
    Eigen::Matrix3d axes;
    axes.col(2) = -satellite.normalized();
    axes.col(1) = axes.col(2).cross((sun - satellite).normalized()).normalized();
    axes.col(0) = axes.col(1).cross(axes.col(2));
    return axes;
}

// =============================================================================
//  Public interface
// =============================================================================

AntexFile AntexParser::parse(const std::string& filePath) const
{
    std::ifstream f(filePath);
    if (!f.is_open())
        throw FileNotFoundException("AntexParser: cannot open '" + filePath + "'.");
    return parseStream(f, filePath);
}

// =============================================================================
//  parseStream
// =============================================================================

AntexFile AntexParser::parseStream(std::istream& stream,
                                    const std::string& source) const
{
    AntexFile out;
    std::string line;
    bool inHeader = true;

    while (std::getline(stream, line)) {
        if (inHeader) {
            if (line.find("END OF HEADER") != std::string::npos) {
                inHeader = false;
            } else if (line.find("ANTEX VERSION") != std::string::npos) {
                out.version = line.substr(0, 8);
            }
            continue;
        }

        if (line.find("START OF ANTENNA") != std::string::npos) {
            AntennaCalib calib;
            if (parseAntennaBlock(stream, source, calib))
                out.antennas.push_back(std::move(calib));
        }
    }

    return out;
}

// =============================================================================
//  parseAntennaBlock
// =============================================================================

bool AntexParser::parseAntennaBlock(std::istream& stream,
                                     const std::string& source,
                                     AntennaCalib& calib)
{
    std::string line;
    bool sawType = false;
    PcvPattern grid;

    while (std::getline(stream, line)) {
        if (line.find("END OF ANTENNA") != std::string::npos)
            return sawType;

        // TYPE / SERIAL NO -- columns 1-20 type, 21-40 serial.
        if (line.find("TYPE / SERIAL NO") != std::string::npos) {
            sawType = true;
            if (line.size() >= 20)
                calib.antennaType = line.substr(0, 20);
            // Trim trailing spaces.
            auto pos = calib.antennaType.find_last_not_of(' ');
            if (pos != std::string::npos)
                calib.antennaType = calib.antennaType.substr(0, pos + 1);

            // Serial number (or satellite SVN code): columns 21-40.
            if (line.size() >= 40) {
                const std::string sn = line.substr(20, 20);
                const auto f = sn.find_first_not_of(' ');
                const auto l = sn.find_last_not_of(' ');
                if (f != std::string::npos)
                    calib.serialNo = sn.substr(f, l - f + 1);
            }

            // Satellite SVN code: columns 41-50 (A10); 51-60 hold the
            // COSPAR ID.  Non-empty only for satellite antennas.
            if (line.size() >= 50) {
                const std::string sc = line.substr(40, 10);
                const auto f = sc.find_first_not_of(' ');
                const auto l = sc.find_last_not_of(' ');
                if (f != std::string::npos) {
                    calib.svCode   = sc.substr(f, l - f + 1);
                    calib.satellite = true;
                }
            }
            continue;
        }

        // VALID FROM / VALID UNTIL -- satellite antennas change with the
        // satellite that carries a PRN, so the epoch window is mandatory.
        if (line.find("VALID FROM") != std::string::npos) {
            calib.validFrom = parseEpoch(line);
            continue;
        }
        if (line.find("VALID UNTIL") != std::string::npos) {
            calib.validUntil = parseEpoch(line);
            continue;
        }

        // DAZI and ZEN1 / ZEN2 / DZEN define the PCV grid of all frequencies.
        if (line.find("DAZI") != std::string::npos && line.size() >= 64
            && line.substr(60, 4) == "DAZI") {
            std::sscanf(line.c_str(), " %lf", &grid.dazi);
            continue;
        }
        if (line.find("ZEN1 / ZEN2 / DZEN") != std::string::npos) {
            std::sscanf(line.c_str(), " %lf %lf %lf", &grid.zen1, &grid.zen2, &grid.dzen);
            continue;
        }

        // START OF FREQUENCY.
        if (line.find("START OF FREQUENCY") != std::string::npos) {
            try {
                AntennaFreq freq = parseFreqBlock(stream, source);
                freq.pcv.zen1 = grid.zen1;
                freq.pcv.zen2 = grid.zen2;
                freq.pcv.dzen = grid.dzen;
                freq.pcv.dazi = grid.dazi;
                // Frequency label: columns 4-6 (format 3X,A1,I2), e.g. "G01".
                if (line.size() >= 6) {
                    std::string lbl = line.substr(3, 3);
                    const auto f = lbl.find_first_not_of(' ');
                    const auto l = lbl.find_last_not_of(' ');
                    if (f != std::string::npos)
                        freq.obsCode = lbl.substr(f, l - f + 1);
                }
                calib.freqs.push_back(std::move(freq));
            } catch (const ParseException&) {
                // Skip malformed frequency block.
            }
        }
    }
    return sawType;
}

// =============================================================================
//  parseFreqBlock
// =============================================================================

AntennaFreq AntexParser::parseFreqBlock(std::istream& stream,
                                         const std::string& source)
{
    AntennaFreq freq;
    std::string line;

    while (std::getline(stream, line)) {
        if (line.find("END OF FREQUENCY") != std::string::npos)
            return freq;

        // NORTH / EAST / UP (receiver) or X / Y / Z (satellite).
        if (line.find("NORTH / EAST UP") != std::string::npos ||
            line.find("NORTH / EAST / UP") != std::string::npos) {
            std::sscanf(line.c_str(), " %lf %lf %lf",
                        &freq.pcoN, &freq.pcoE, &freq.pcoU);
            continue;
        }
        // Some ANTEX files label satellite PCO as "X / Y / Z".
        if (line.find("X / Y / Z") != std::string::npos) {
            std::sscanf(line.c_str(), " %lf %lf %lf",
                        &freq.pcoN, &freq.pcoE, &freq.pcoU);
            continue;
        }

        // NOAZI row (non-azimuth-dependent PCV).
        // NOAZI row: format 3X,A5 -- the label sits in columns 4-8.
        if (line.size() >= 8 && line.substr(3, 5) == "NOAZI") {
            freq.pcv.pcv.push_back(parsePcvRow(line.substr(8)));
            continue;
        }

        // Azimuth-dependent row: starts with numeric azimuth.
        // strtod instead of istringstream: constructing a stream per line is
        // very slow with MinGW (igs20.atx has ~1.5 million PCV rows).
        if (!line.empty() && (line[0] == ' ' || std::isdigit(static_cast<unsigned char>(line[0])))) {
            const char* begin = line.c_str();
            char*       end   = nullptr;
            const double az = std::strtod(begin, &end);
            if (end != begin) {
                freq.pcv.azimuths.push_back(az);
                freq.pcv.pcv.push_back(parsePcvRow(std::string(end)));
            }
        }
    }
    throw ParseException("AntexParser: END OF FREQUENCY not found in '" + source + "'.");
}

// =============================================================================
//  parseEpoch
// =============================================================================

double AntexParser::parseEpoch(const std::string& line)
{
    int    yr = 0, mo = 0, dy = 0, hr = 0, mi = 0;
    double sc = 0.0;
    if (std::sscanf(line.c_str(), "%d %d %d %d %d %lf",
                    &yr, &mo, &dy, &hr, &mi, &sc) != 6)
        return 0.0;

    // Gregorian calendar -> Julian Day Number -> GPS total seconds.
    // Leap seconds are ignored: validity windows are day-level boundaries.
    constexpr int    GPS_EPOCH_JDN   = 2444245;
    constexpr double SECONDS_PER_DAY = 86400.0;
    const int a   = (14 - mo) / 12;
    const int y   = yr + 4800 - a;
    const int m   = mo + 12 * a - 3;
    const int jdn = dy + (153*m + 2)/5 + 365*y + y/4 - y/100 + y/400 - 32045;
    return static_cast<double>(jdn - GPS_EPOCH_JDN) * SECONDS_PER_DAY
         + static_cast<double>(hr) * 3600.0
         + static_cast<double>(mi) * 60.0
         + sc;
}

// =============================================================================
//  parsePcvRow
// =============================================================================

std::vector<double> AntexParser::parsePcvRow(const std::string& line)
{
    std::vector<double> vals;
    const char* p = line.c_str();
    for (;;) {
        char* end = nullptr;
        const double v = std::strtod(p, &end);
        if (end == p) break;
        vals.push_back(v);
        p = end;
    }
    return vals;
}

// =============================================================================
//  pcvMm
// =============================================================================

namespace loki::gnss {

double pcvMm(const PcvPattern& pcv, double zenDeg, double azDeg)
{
    if (pcv.pcv.empty() || pcv.dzen <= 0.0) return 0.0;

    // Linear interpolation along the zenith grid of one row, clamped to the
    // grid limits (observations below the calibrated range keep the edge value).
    auto alongZen = [&](const std::vector<double>& row) -> double {
        if (row.empty()) return 0.0;
        const double pos  = (zenDeg - pcv.zen1) / pcv.dzen;
        const double last = static_cast<double>(row.size() - 1);
        if (pos <= 0.0)  return row.front();
        if (pos >= last) return row.back();
        const auto   i = static_cast<std::size_t>(pos);
        const double w = pos - static_cast<double>(i);
        return row[i] * (1.0 - w) + row[i + 1] * w;
    };

    const std::size_t nAz = pcv.azimuths.size();
    if (azDeg < 0.0 || pcv.dazi <= 0.0 || nAz < 2 || pcv.pcv.size() != nAz + 1)
        return alongZen(pcv.pcv.front());

    constexpr double FULL_CIRCLE_DEG = 360.0;
    const double az = std::fmod(azDeg, FULL_CIRCLE_DEG);
    const double pos = (az - pcv.azimuths.front()) / pcv.dazi;
    auto i = static_cast<std::size_t>(std::max(0.0, pos));
    if (i >= nAz - 1) i = nAz - 2;
    const double w = std::clamp(pos - static_cast<double>(i), 0.0, 1.0);
    return alongZen(pcv.pcv[i + 1]) * (1.0 - w) + alongZen(pcv.pcv[i + 2]) * w;
}

} // namespace loki::gnss
