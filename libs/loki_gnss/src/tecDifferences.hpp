#pragma once

#include <loki/gnss/ionoAnalyzer.hpp>

#include <algorithm>
#include <cmath>
#include <vector>

namespace loki::gnss {

/// Collects differences of TEC one by one, values that are not finite are skipped (internal).
class TecDifferences {
public:
    void add(double d)
    {
        if (std::isfinite(d)) m_values.push_back(d);
    }
    [[nodiscard]] TecAgreement result() const
    {
        TecAgreement a;
        a.n = m_values.size();
        if (a.n == 0) return a;
        double sum = 0.0, squares = 0.0;
        a.largest = m_values.front();
        for (const double d : m_values) {
            sum += d;
            squares += d * d;
            if (std::abs(d) > std::abs(a.largest)) a.largest = d;
        }
        a.mean = sum / static_cast<double>(a.n);
        a.rms  = std::sqrt(squares / static_cast<double>(a.n));
        return a;
    }
    /// Median of absolute values, NaN without values.
    [[nodiscard]] double median() const
    {
        if (m_values.empty()) return std::numeric_limits<double>::quiet_NaN();
        std::vector<double> v;
        for (const double d : m_values) v.push_back(std::abs(d));
        const auto middle = v.begin() + static_cast<std::ptrdiff_t>(v.size() / 2);
        std::nth_element(v.begin(), middle, v.end());
        return *middle;
    }

private:
    std::vector<double> m_values;
};

} // namespace loki::gnss
