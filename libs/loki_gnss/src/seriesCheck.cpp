#include <loki/gnss/seriesCheck.hpp>

#include <loki/core/exceptions.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>

using namespace loki;

namespace loki::gnss {

namespace {

/// Comparison of one value with its neighbours.
struct Comparison {
    Eigen::Vector3d error{Eigen::Vector3d::Zero()};
    double          size{0.0};      ///< Error divided by its growth in the extrapolation, 0 = not compared.
};

Comparison compare(const std::vector<double>& t, const std::vector<Eigen::Vector3d>& v,
                   const std::vector<std::size_t>& kept, std::size_t at, const WrongValueSearch& s)
{
    const auto n = static_cast<std::size_t>(s.neighbours);
    if (kept.size() < n + 1) return {};
    // Window of n + 1 kept values around the tested one.
    const std::size_t first = std::min(at - std::min(at, n / 2), kept.size() - n - 1);
    const double      span  = t[kept[first + n]] - t[kept[first]];
    if (s.maxSpan > 0.0 && span > s.maxSpan) return {};

    const double                 t0 = t[kept[at]];
    Eigen::MatrixXd              a(s.neighbours, s.degree + 1);
    Eigen::Matrix<double, Eigen::Dynamic, 3> y(s.neighbours, 3);
    Eigen::Index                 row = 0;
    for (std::size_t i = first; i <= first + n; ++i) {
        if (i == at) continue;
        const double x = (t[kept[i]] - t0) / span;
        double       p = 1.0;
        for (Eigen::Index k = 0; k <= s.degree; ++k, p *= x) a(row, k) = p;
        y.row(row++) = (v[kept[i]] - v[kept[at]]).transpose();
    }
    // The value of the polynomial at the tested time is its first coefficient.
    const Eigen::HouseholderQR<Eigen::MatrixXd> qr(a);
    Eigen::VectorXd unit = Eigen::VectorXd::Zero(s.degree + 1);
    unit(0)              = 1.0;
    const Eigen::MatrixXd r = qr.matrixQR().topRows(s.degree + 1).triangularView<Eigen::Upper>();
    const Eigen::VectorXd w = r.transpose().triangularView<Eigen::Lower>().solve(unit);
    const Eigen::MatrixXd q = qr.householderQ() * Eigen::MatrixXd::Identity(s.neighbours, s.degree + 1);
    Comparison c;
    c.error = -(w.transpose() * (q.transpose() * y)).transpose();
    c.size  = c.error.norm() / std::sqrt(1.0 + w.squaredNorm());
    return c;
}

} // namespace

std::vector<WrongValue> findWrongValues(const std::vector<double>& times, const std::vector<Eigen::Vector3d>& values,
                                        const WrongValueSearch& s)
{
    if (times.size() != values.size()) throw DataException("findWrongValues: times and values differ in size.");
    if (s.degree < 0 || s.neighbours <= s.degree + 1)
        throw DataException("findWrongValues: too few neighbours for the degree of the polynomial.");

    std::vector<std::size_t> kept(times.size());
    for (std::size_t i = 0; i < kept.size(); ++i) kept[i] = i;
    std::vector<Comparison> found;
    for (std::size_t i = 0; i < kept.size(); ++i) found.push_back(compare(times, values, kept, i, s));

    std::vector<WrongValue> out;
    while (out.size() < s.maxCount) {
        const auto worst = std::max_element(found.begin(), found.end(),
                                            [](const Comparison& a, const Comparison& b) { return a.size < b.size; });
        if (worst == found.end() || worst->size <= s.limit) break;
        const auto at = worst - found.begin();
        out.push_back({kept[static_cast<std::size_t>(at)], worst->error});
        kept.erase(kept.begin() + at);
        found.erase(worst);
        // Only the windows near the value that was left out change.
        const auto from = static_cast<std::size_t>(std::max<std::ptrdiff_t>(0, at - s.neighbours - 1));
        const auto to   = std::min(kept.size(), static_cast<std::size_t>(at + s.neighbours + 1));
        for (std::size_t i = from; i < to; ++i) found[i] = compare(times, values, kept, i, s);
    }
    std::sort(out.begin(), out.end(), [](const WrongValue& a, const WrongValue& b) { return a.index < b.index; });
    return out;
}

double commonInterval(const std::vector<double>& times)
{
    constexpr double           MS = 1000.0;
    std::map<long long, int>   counts;
    for (std::size_t i = 1; i < times.size(); ++i) ++counts[std::llround((times[i] - times[i - 1]) * MS)];
    const auto most = std::max_element(counts.begin(), counts.end(),
                                       [](const auto& a, const auto& b) { return a.second < b.second; });
    return most == counts.end() ? 0.0 : static_cast<double>(most->first) / MS;
}

double medianOf(std::vector<double> v)
{
    if (v.empty()) return std::numeric_limits<double>::quiet_NaN();
    const auto middle = v.begin() + static_cast<std::ptrdiff_t>(v.size() / 2);
    std::nth_element(v.begin(), middle, v.end());
    if (v.size() % 2 == 1) return *middle;
    return 0.5 * (*middle + *std::max_element(v.begin(), middle));
}

} // namespace loki::gnss
