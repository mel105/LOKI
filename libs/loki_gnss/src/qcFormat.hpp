#pragma once

#include <loki/gnss/gnssTypes.hpp>

#include <cmath>
#include <cstdio>
#include <iomanip>
#include <sstream>
#include <string>

/**
 * @file qcFormat.hpp
 * @brief Numbers and times in the output of loki_gnss_qc (internal).
 */
namespace loki::gnss::qcreport {

/// Number with a fixed count of decimals, "-" for NaN.
inline std::string fixed(double v, int decimals)
{
    if (!std::isfinite(v)) return "-";
    std::ostringstream o;
    o << std::fixed << std::setprecision(decimals) << v;
    return o.str();
}

/// Modified Julian date in GPS time, the same as the epochs in the RINEX file.
inline double mjdGps(const GpsTime& t)
{
    constexpr double GPS_EPOCH_MJD = 44244.0;
    return GPS_EPOCH_MJD + 7.0 * t.week + t.sow / 86400.0;
}

} // namespace loki::gnss::qcreport
