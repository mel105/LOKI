#include <loki/gnss/signalBands.hpp>

using namespace loki;

namespace loki::gnss {

namespace {

constexpr double MHZ     = 1.0e6;
constexpr double E1      = 1575.42 * MHZ;     // also L1, B1C
constexpr double L2      = 1227.60 * MHZ;
constexpr double L5      = 1176.45 * MHZ;     // also E5a, B2a
constexpr double E6      = 1278.75 * MHZ;
constexpr double E5B     = 1207.14 * MHZ;     // also B2I, B2b
constexpr double E5      = 1191.795 * MHZ;
constexpr double B1I     = 1561.098 * MHZ;
constexpr double B3      = 1268.52 * MHZ;
constexpr double G1      = 1602.0 * MHZ,    G1_STEP = 0.5625 * MHZ;
constexpr double G2      = 1246.0 * MHZ,    G2_STEP = 0.4375 * MHZ;
constexpr double G3      = 1202.025 * MHZ;
constexpr double G1A     = 1600.995 * MHZ;
constexpr double G2A     = 1248.06 * MHZ;

} // namespace

char systemLetter(GnssSystem system)
{
    switch (system) {
        case GnssSystem::GPS:     return 'G';
        case GnssSystem::GLONASS: return 'R';
        case GnssSystem::GALILEO: return 'E';
        case GnssSystem::BEIDOU:  return 'C';
        case GnssSystem::QZSS:    return 'J';
        case GnssSystem::SBAS:    return 'S';
        default:                  return '?';
    }
}

std::string systemConfigName(GnssSystem system)
{
    switch (system) {
        case GnssSystem::GPS:     return "GPS";
        case GnssSystem::GLONASS: return "GLONASS";
        case GnssSystem::GALILEO: return "GALILEO";
        case GnssSystem::BEIDOU:  return "BEIDOU";
        case GnssSystem::QZSS:    return "QZSS";
        case GnssSystem::SBAS:    return "SBAS";
        default:                  return "UNKNOWN";
    }
}

std::string satelliteName(GnssSystem system, int prn)
{
    const std::string number = std::to_string(prn);
    return systemLetter(system) + (number.size() < 2 ? "0" + number : number);
}

double bandFrequency(GnssSystem system, char band, int channel)
{
    switch (system) {
        case GnssSystem::GPS:
        case GnssSystem::QZSS:
            return band == '1' ? E1 : band == '2' ? L2 : band == '5' ? L5
                 : band == '6' && system == GnssSystem::QZSS ? E6 : 0.0;
        case GnssSystem::GALILEO:
            return band == '1' ? E1 : band == '5' ? L5 : band == '6' ? E6
                 : band == '7' ? E5B : band == '8' ? E5 : 0.0;
        case GnssSystem::GLONASS:
            return band == '1' ? G1 + channel * G1_STEP : band == '2' ? G2 + channel * G2_STEP
                 : band == '3' ? G3 : band == '4' ? G1A : band == '6' ? G2A : 0.0;
        case GnssSystem::BEIDOU:
            return band == '1' ? E1 : band == '2' ? B1I : band == '5' ? L5
                 : band == '6' ? B3 : band == '7' ? E5B : band == '8' ? E5 : 0.0;
        case GnssSystem::SBAS:
            return band == '1' ? E1 : band == '5' ? L5 : 0.0;
        default:
            return 0.0;
    }
}

} // namespace loki::gnss
