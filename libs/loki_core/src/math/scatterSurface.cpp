#include <loki/math/scatterSurface.hpp>

#include <loki/core/exceptions.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <optional>

using namespace loki;

namespace loki::math {

namespace {

constexpr Eigen::Index CONSTANT = 1, SLOPE = 3;
constexpr double       SINGULAR = 1.0e-12;

/// Inverse, empty for a singular matrix. rcond() of Eigen is only an estimate and can miss a zero pivot.
std::optional<Eigen::MatrixXd> invert(const Eigen::MatrixXd& a)
{
    const auto      norm    = [](const Eigen::MatrixXd& m) { return m.cwiseAbs().colwise().sum().maxCoeff(); };
    Eigen::MatrixXd inverse = a.partialPivLu().inverse();
    if (!inverse.allFinite() || !(1.0 > SINGULAR * norm(a) * norm(inverse))) return std::nullopt;
    return inverse;
}

} // namespace

// Everything is divided by the sill, so that large variances do not spoil the system.
double ScatterSurface::_kernel(double r) const
{
    if (m_model.kernel == SurfaceKernel::EXPONENTIAL) return std::exp(-r / m_model.range);
    const double s = r / m_scale;
    return s > 0.0 ? s * s * std::log(s) : 0.0;
}

ScatterSurface::ScatterSurface(std::vector<SurfacePoint> points, const SurfaceModel& model)
    : m_points(std::move(points)), m_model(model)
{
    if (!(model.sill > 0.0) || model.noise < 0.0
        || (model.kernel == SurfaceKernel::EXPONENTIAL && !(model.range > 0.0)))
        throw DataException("ScatterSurface: the sill and range must be > 0, the noise >= 0.");
    m_terms      = model.slope || model.kernel == SurfaceKernel::THIN_PLATE ? SLOPE : CONSTANT;
    const auto n = static_cast<Eigen::Index>(m_points.size());
    if (n <= m_terms)
        throw DataException("ScatterSurface: " + std::to_string(n) + " points are too few.");

    // The trend is computed from the middle and in the size of the area, otherwise the system loses digits.
    double x1 = m_points[0].x, x2 = x1, y1 = m_points[0].y, y2 = y1;
    for (const auto& p : m_points) {
        x1 = std::min(x1, p.x), x2 = std::max(x2, p.x);
        y1 = std::min(y1, p.y), y2 = std::max(y2, p.y);
    }
    m_x0    = 0.5 * (x1 + x2);
    m_y0    = 0.5 * (y1 + y2);
    m_scale = std::max(x2 - x1, y2 - y1);
    if (!(m_scale > 0.0)) throw SingularMatrixException("ScatterSurface: all points are at one place.");

    Eigen::MatrixXd a      = Eigen::MatrixXd::Zero(n + m_terms, n + m_terms);
    Eigen::VectorXd values = Eigen::VectorXd::Zero(n + m_terms);
    for (Eigen::Index i = 0; i < n; ++i) {
        const auto& p = m_points[static_cast<std::size_t>(i)];
        a.row(i)      = _row(p.x, p.y).transpose();
        a.block(n, i, m_terms, 1) = a.block(i, n, 1, m_terms).transpose();
        values(i)                 = p.value;
        a(i, i) += m_model.noise / m_model.sill;
    }
    auto inverse = invert(a);
    if (!inverse) throw SingularMatrixException("ScatterSurface: the points do not define the surface.");
    m_inverse = std::move(*inverse);
    m_weights = m_inverse * values;
}

Eigen::VectorXd ScatterSurface::_row(double x, double y) const
{
    const auto      n = static_cast<Eigen::Index>(m_points.size());
    Eigen::VectorXd out(n + m_terms);
    for (Eigen::Index i = 0; i < n; ++i) {
        const auto& p = m_points[static_cast<std::size_t>(i)];
        out(i)        = _kernel(std::hypot(x - p.x, y - p.y));
    }
    out(n) = 1.0;
    if (m_terms == SLOPE) {
        out(n + 1) = (x - m_x0) / m_scale;
        out(n + 2) = (y - m_y0) / m_scale;
    }
    return out;
}

SurfaceValue ScatterSurface::at(double x, double y) const
{
    const Eigen::VectorXd row = _row(x, y);
    SurfaceValue          out{row.dot(m_weights), std::numeric_limits<double>::quiet_NaN()};
    if (m_model.kernel == SurfaceKernel::EXPONENTIAL)
        out.variance = m_model.sill * std::max(0.0, 1.0 - row.dot(m_inverse * row));
    return out;
}

double ScatterSurface::valueAt(double x, double y) const { return _row(x, y).dot(m_weights); }

std::vector<double> ScatterSurface::withoutGroups() const
{
    std::map<std::size_t, std::vector<std::size_t>> groups;
    for (std::size_t i = 0; i < m_points.size(); ++i) groups[m_points[i].group].push_back(i);
    std::vector<double> out(m_points.size(), std::numeric_limits<double>::quiet_NaN());
    if (groups.size() < 2) return out;
    for (const auto& [group, members] : groups) {
        // Error of the prediction of a block: inverse of its block of the inverse times its weights.
        const auto      n = static_cast<Eigen::Index>(members.size());
        Eigen::MatrixXd block(n, n);
        Eigen::VectorXd right(n);
        for (Eigen::Index i = 0; i < n; ++i) {
            const auto row = static_cast<Eigen::Index>(members[static_cast<std::size_t>(i)]);
            right(i)       = m_weights(row);
            for (Eigen::Index j = 0; j < n; ++j)
                block(i, j) = m_inverse(row, static_cast<Eigen::Index>(members[static_cast<std::size_t>(j)]));
        }
        const auto inverse = invert(block);
        if (!inverse) continue;
        const Eigen::VectorXd error = *inverse * right;
        for (Eigen::Index i = 0; i < n; ++i) {
            const std::size_t k = members[static_cast<std::size_t>(i)];
            out[k]              = m_points[k].value - error(i);
        }
    }
    return out;
}

} // namespace loki::math
