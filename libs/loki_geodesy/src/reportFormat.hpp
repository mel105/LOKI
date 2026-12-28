#pragma once

#include <cmath>
#include <iomanip>
#include <sstream>
#include <string>

/**
 * @file reportFormat.hpp
 * @brief Numbers in the protocols of loki_geodesy (internal).
 */
namespace loki::geodesyreport {

/// Number with a fixed count of decimals, "-" for NaN.
inline std::string fixed(double v, int decimals)
{
    if (std::isnan(v)) return "-";
    std::ostringstream o;
    o << std::fixed << std::setprecision(decimals) << v;
    return o.str();
}

/// Number with an exponent, "-" for NaN.
inline std::string scientific(double v, int decimals = 4)
{
    if (std::isnan(v)) return "-";
    std::ostringstream o;
    o << std::scientific << std::setprecision(decimals) << v;
    return o.str();
}

} // namespace loki::geodesyreport
