#include <loki/geodesy/oceanTide.hpp>

#include "tideTable.hpp"

#include <loki/core/exceptions.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <complex>
#include <fstream>
#include <numbers>
#include <numeric>
#include <sstream>

using namespace loki;

namespace loki::geodesy {

namespace {

constexpr double      PI      = std::numbers::pi;
constexpr std::size_t TIDES   = BLQ_TIDES.size();
constexpr int         SPECIES = 3;      // long-period, diurnal, semidiurnal

/// Doodson's numbers of BLQ_TIDES.
constexpr std::array<std::array<int, 6>, TIDES> BLQ_NUMBERS{{
    {2, 0, 0, 0, 0, 0}, {2, 2, -2, 0, 0, 0}, {2, -1, 0, 1, 0, 0}, {2, 2, 0, 0, 0, 0},
    {1, 1, 0, 0, 0, 0}, {1, -1, 0, 0, 0, 0}, {1, 1, -2, 0, 0, 0}, {1, -2, 0, 1, 0, 0},
    {0, 2, 0, 0, 0, 0}, {0, 1, 0, -1, 0, 0}, {0, 0, 2, 0, 0, 0},
}};

/// Cycles per day of tau, s, h, p, N', p_s. They change by less than 1e-9 in a century.
constexpr std::array<double, 6> SPEEDS{0.9661368080, 0.0366011013, 0.0027379093,
                                       0.0003094542, 0.0001470938, 0.0000001307};

double frequencyOf(const std::array<int, 6>& doodson)
{
    return std::inner_product(doodson.begin(), doodson.end(), SPEEDS.begin(), 0.0);
}

/// Cubic spline of complex values; slopes at the ends from a parabola through three nodes.
class ResponseSpline {
public:
    void add(double x, std::complex<double> y) { m_nodes.emplace_back(x, y); }

    void prepare()
    {
        std::sort(m_nodes.begin(), m_nodes.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
        const Eigen::Index n = static_cast<Eigen::Index>(m_nodes.size());
        m_second             = Eigen::VectorXcd::Zero(n);
        if (n <= SPECIES) return;       // three long-period tides: straight lines
        Eigen::MatrixXcd A = Eigen::MatrixXcd::Zero(n, n);
        Eigen::VectorXcd b(n);
        for (Eigen::Index i = 1; i + 1 < n; ++i) {
            A(i, i - 1) = _h(i - 1);
            A(i, i)     = 2.0 * (_h(i - 1) + _h(i));
            A(i, i + 1) = _h(i);
            b(i)        = 6.0 * (_slope(i) - _slope(i - 1));
        }
        // Derivative at the outer end of two neighbouring intervals, outer and inner.
        const auto edge = [this](Eigen::Index outer, Eigen::Index inner) {
            return _slope(outer) + (_slope(outer) - _slope(inner)) * _h(outer) / (_h(outer) + _h(inner));
        };
        A(0, 0)         = 2.0 * _h(0);
        A(0, 1)         = _h(0);
        b(0)            = 6.0 * (_slope(0) - edge(0, 1));
        A(n - 1, n - 1) = 2.0 * _h(n - 2);
        A(n - 1, n - 2) = _h(n - 2);
        b(n - 1)        = 6.0 * (edge(n - 2, n - 3) - _slope(n - 2));
        m_second        = A.partialPivLu().solve(b);
    }

    /// Outside the nodes the nearest value is used.
    [[nodiscard]] std::complex<double> operator()(double x) const
    {
        if (x <= m_nodes.front().first) return m_nodes.front().second;
        if (x >= m_nodes.back().first) return m_nodes.back().second;
        Eigen::Index i = 0;
        while (m_nodes[static_cast<std::size_t>(i) + 1].first < x) ++i;
        const double h = _h(i), a = _x(i + 1) - x, b = x - _x(i);
        return (m_second(i) * a * a * a + m_second(i + 1) * b * b * b) / (6.0 * h)
               + (_y(i) / h - m_second(i) * h / 6.0) * a + (_y(i + 1) / h - m_second(i + 1) * h / 6.0) * b;
    }

private:
    std::vector<std::pair<double, std::complex<double>>> m_nodes;
    Eigen::VectorXcd                                     m_second;

    [[nodiscard]] double _x(Eigen::Index i) const { return m_nodes[static_cast<std::size_t>(i)].first; }
    [[nodiscard]] std::complex<double> _y(Eigen::Index i) const { return m_nodes[static_cast<std::size_t>(i)].second; }
    [[nodiscard]] double _h(Eigen::Index i) const { return _x(i + 1) - _x(i); }
    [[nodiscard]] std::complex<double> _slope(Eigen::Index i) const { return (_y(i + 1) - _y(i)) / _h(i); }
};

/// Words of a line as numbers; empty if the first one is not a number.
std::vector<double> numbersIn(const std::string& line, const std::string& where)
{
    std::istringstream  in(line);
    std::vector<double> out;
    std::string         word;
    while (in >> word) {
        std::size_t used  = 0;
        double      value = 0.0;
        try {
            value = std::stod(word, &used);
        } catch (const std::exception&) {
            used = 0;
        }
        if (used != word.size() || !std::isfinite(value)) {
            if (out.empty()) return {};
            throw ParseException(where + ": '" + word + "' is not a number.");
        }
        out.push_back(value);
    }
    return out;
}

/// Latitude and longitude after "lon/lat:" in a comment.
std::optional<Eigen::Vector2d> placeIn(const std::string& comment)
{
    const std::string key   = "lon/lat:";
    const std::size_t at    = comment.find(key);
    if (at == std::string::npos) return {};
    std::istringstream in(comment.substr(at + key.size()));
    double             lon = 0.0, lat = 0.0;
    if (!(in >> lon >> lat)) return {};
    return Eigen::Vector2d(lat, lon);
}

} // namespace

std::vector<OceanLoading> readBlq(const std::filesystem::path& path)
{
    constexpr int ROWS = 3;
    std::ifstream file(path);
    if (!file.is_open()) throw FileNotFoundException("Cannot open the ocean loading file " + path.string());
    std::vector<OceanLoading> out;
    std::string               line;
    int                       number = 0, row = 2 * ROWS;
    const auto                where  = [&] { return path.filename().string() + ", line " + std::to_string(number); };
    const auto                complete = [&] {
        if (!out.empty() && row < 2 * ROWS) {
            throw ParseException(where() + ": station '" + out.back().station
                                 + "' needs 3 lines of amplitudes and 3 lines of phases.");
        }
    };
    while (std::getline(file, line)) {
        ++number;
        const std::size_t first = line.find_first_not_of(" \t\r");
        if (first == std::string::npos) continue;
        line = line.substr(first, line.find_last_not_of(" \t\r") - first + 1);
        if (line.starts_with("$$")) {
            if (!out.empty() && row == 0) {
                if (const auto place = placeIn(line)) out.back().place = place;
            }
            if (const std::size_t at = line.find("COLUMN ORDER:"); at != std::string::npos) {
                std::istringstream in(line.substr(line.find(':', at) + 1));
                std::string        tide;
                for (const std::string expected : BLQ_TIDES) {
                    const bool same = static_cast<bool>(in >> tide) && tide.size() == expected.size()
                        && std::equal(tide.begin(), tide.end(), expected.begin(), [](char a, char b) {
                               return std::tolower(static_cast<unsigned char>(a))
                                      == std::tolower(static_cast<unsigned char>(b)); });
                    if (!same) throw ParseException(where() + ": the order of the tides must be M2 S2 N2 K2 K1 O1 "
                                                    "P1 Q1 Mf Mm Ssa.");
                }
            }
            continue;
        }
        const std::vector<double> values = row < 2 * ROWS ? numbersIn(line, where()) : std::vector<double>{};
        if (values.empty()) {
            complete();
            out.emplace_back().station = line;
            row = 0;
            continue;
        }
        if (values.size() != TIDES) throw ParseException(where() + ": 11 numbers are needed, one for every tide.");
        auto& table = row < ROWS ? out.back().amplitude : out.back().phase;
        table.row(row % ROWS) = Eigen::Map<const Eigen::Matrix<double, 1, 11>>(values.data());
        ++row;
    }
    complete();
    if (out.empty()) throw ParseException("No stations in the ocean loading file " + path.string());
    return out;
}

OceanTide::OceanTide(const OceanLoading& loading)
{
    constexpr Eigen::Index TERMS = static_cast<Eigen::Index>(TIDE_TERMS.size());
    m_cos.setZero(3, TERMS);
    m_sin.setZero(3, TERMS);
    // Rows of the file are up, west, south; here east, north, up.
    const std::array<std::pair<Eigen::Index, double>, 3> target{{{2, 1.0}, {0, -1.0}, {1, -1.0}}};
    for (Eigen::Index row = 0; row < 3; ++row) {
        std::array<ResponseSpline, SPECIES> response;
        for (std::size_t i = 0; i < TIDES; ++i) {
            const auto& number = BLQ_NUMBERS[i];
            const auto  term   = std::find_if(TIDE_TERMS.begin(), TIDE_TERMS.end(),
                                              [&number](const TideTerm& t) { return t.doodson == number; });
            const auto  column = static_cast<Eigen::Index>(i);
            response[static_cast<std::size_t>(number[0])].add(
                frequencyOf(number), std::polar(1.0, -loading.phase(row, column) * PI / 180.0)
                                         * (loading.amplitude(row, column) / std::abs(term->amplitude)));
        }
        for (ResponseSpline& r : response) r.prepare();
        const auto [to, sign] = target[static_cast<std::size_t>(row)];
        for (Eigen::Index i = 0; i < TERMS; ++i) {
            const TideTerm& t       = TIDE_TERMS[static_cast<std::size_t>(i)];
            const auto      species = static_cast<std::size_t>(t.doodson[0]);
            // The phase of the potential at Greenwich is 180, 90 and 0 degrees by the species.
            const std::complex<double> c = sign * t.amplitude * response[species](frequencyOf(t.doodson))
                                           * std::polar(1.0, (2.0 - t.doodson[0]) * PI / 2.0);
            m_cos(to, i) = c.real();
            m_sin(to, i) = -c.imag();
        }
    }
}

Eigen::Vector3d OceanTide::movement(const std::array<double, 6>& arguments) const
{
    Eigen::Vector3d sum = Eigen::Vector3d::Zero();
    for (Eigen::Index i = 0; i < m_cos.cols(); ++i) {
        const auto&  d = TIDE_TERMS[static_cast<std::size_t>(i)].doodson;
        const double a = std::inner_product(d.begin(), d.end(), arguments.begin(), 0.0);
        sum += m_cos.col(i) * std::cos(a) + m_sin.col(i) * std::sin(a);
    }
    return sum;
}

} // namespace loki::geodesy
