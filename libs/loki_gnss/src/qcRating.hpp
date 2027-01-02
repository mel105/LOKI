#pragma once

#include <loki/gnss/gnssQcAnalyzer.hpp>

#include "qcFormat.hpp"

#include <string>
#include <vector>

/**
 * @file qcRating.hpp
 * @brief Comparison of values with the limits of loki_gnss_qc (internal).
 */
namespace loki::gnss::qcrating {

using qcreport::fixed;

/// Verdict of a value that should be large.
inline QcVerdict atLeast(double value, const GnssQcLimit& limit)
{
    return value < limit.bad ? QcVerdict::BAD : value < limit.warning ? QcVerdict::WARNING : QcVerdict::GOOD;
}

/// Verdict of a value that should be small.
inline QcVerdict atMost(double value, const GnssQcLimit& limit)
{
    return value > limit.bad ? QcVerdict::BAD : value > limit.warning ? QcVerdict::WARNING : QcVerdict::GOOD;
}

/// ", limit 95 %" when the verdict is not good.
inline std::string limitText(QcVerdict verdict, const GnssQcLimit& limit, int decimals, const std::string& unit)
{
    if (verdict == QcVerdict::GOOD) return {};
    return ", limit " + fixed(verdict == QcVerdict::BAD ? limit.bad : limit.warning, decimals) + unit;
}

/// "G01, G02".
inline std::string join(const std::vector<std::string>& parts)
{
    std::string out;
    for (const auto& p : parts) out += (out.empty() ? "" : ", ") + p;
    return out;
}

} // namespace loki::gnss::qcrating
