#include <loki/geodesy/epochComparison.hpp>

#include "networkTests.hpp"

#include <loki/core/exceptions.hpp>
#include <loki/stats/distributions.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>
#include <string>

using namespace loki;

namespace loki::geodesy {

namespace {

using Indices = std::vector<std::size_t>;

constexpr double NOT_A_NUMBER  = std::numeric_limits<double>::quiet_NaN();
constexpr double MIN_EIGEN     = 1.0e-10;       // relative, below it the matrix is singular
constexpr double SAME_POSITION = 1.0e-6;        // [m], for fixed points

Eigen::Index at(std::size_t p) { return static_cast<Eigen::Index>(2 * p); }

int parameterCount(EpochDatum d)
{
    switch (d) {
        case EpochDatum::GIVEN:      return 0;
        case EpochDatum::SHIFT:      return 2;
        case EpochDatum::RIGID:      return 3;
        case EpochDatum::SIMILARITY: break;
    }
    return 4;
}

/// Fewer stable points say nothing about each other.
std::size_t minimumStable(EpochDatum d) { return d == EpochDatum::SHIFT ? 2 : 3; }

Eigen::MatrixXd submatrix(const Eigen::MatrixXd& m, const Indices& rows, const Indices& columns)
{
    Eigen::MatrixXd out(2 * rows.size(), 2 * columns.size());
    for (std::size_t i = 0; i < rows.size(); ++i) {
        for (std::size_t k = 0; k < columns.size(); ++k) {
            out.block<2, 2>(at(i), at(k)) = m.block<2, 2>(at(rows[i]), at(columns[k]));
        }
    }
    return out;
}

/// Fit of the datum parameters to a group of points.
struct Fit {
    Eigen::MatrixXd weight;         // inverse covariance with the datum directions made free
    Eigen::MatrixXd gain;           // parameters = gain * differences
    Eigen::MatrixXd covariance;     // of the parameters
    Eigen::VectorXd parameters;
    GroupTest       test;
    Eigen::VectorXd force;          // projected weight * differences
    Eigen::MatrixXd projected;      // weight without the part that the parameters absorb
};

class Comparison {
public:
    Comparison(const std::vector<Eigen::Vector2d>& first, const std::vector<Eigen::Vector2d>& second,
               const Eigen::MatrixXd& c1, const Eigen::MatrixXd& c2, const EpochSettings& settings)
        : m_settings(settings), m_n(first.size())
    {
        check(first, second, c1, c2);
        m_covariance = 0.5 * (c1 + c1.transpose());
        Eigen::MatrixXd other = 0.5 * (c2 + c2.transpose());
        m_difference.resize(at(m_n));
        m_design = Eigen::MatrixXd::Zero(at(m_n), parameterCount(settings.datum));
        if (settings.datum == EpochDatum::GIVEN) {
            for (std::size_t p = 0; p < m_n; ++p) {
                m_difference.segment<2>(at(p)) = second[p] - first[p];
            }
        } else {
            align(first, second, other);
        }
        m_covariance += other;
        findFixed();
    }

    EpochComparison run()
    {
        m_out.points.resize(m_n);
        if (m_settings.datum == EpochDatum::GIVEN) {
            testGiven();
        } else {
            fitDatum();
        }
        return std::move(m_out);
    }

private:
    const EpochSettings& m_settings;
    std::size_t          m_n;
    Eigen::VectorXd      m_difference;      // second minus first, after the approximate alignment
    Eigen::MatrixXd      m_covariance;      // of m_difference
    Eigen::MatrixXd      m_design;          // effect of the datum parameters, similar column sizes
    double               m_size{1.0};       // scales the rotation and the scale in m_design
    double               m_rotation{0.0};   // already removed by the alignment, clockwise
    std::vector<bool>    m_fixed;
    EpochComparison      m_out;

    void check(const std::vector<Eigen::Vector2d>& first, const std::vector<Eigen::Vector2d>& second,
               const Eigen::MatrixXd& c1, const Eigen::MatrixXd& c2) const
    {
        const Eigen::Index size = at(m_n);
        if (m_n == 0) throw DataException("The two epochs have no common point.");
        if (second.size() != m_n || c1.rows() != size || c1.cols() != size || c2.rows() != size
            || c2.cols() != size) {
            throw DataException("The epochs do not have the same number of points.");
        }
        for (std::size_t p = 0; p < m_n; ++p) {
            if (!first[p].allFinite() || !second[p].allFinite()) {
                throw DataException("Wrong coordinates of point " + std::to_string(p + 1) + ".");
            }
        }
        if (!c1.allFinite() || !c2.allFinite()) throw DataException("Wrong accuracy of the points.");
        for (const std::size_t p : m_settings.reference) {
            if (p >= m_n) throw DataException("A reference point does not exist.");
        }
    }

    Indices candidates() const
    {
        if (!m_settings.reference.empty()) return m_settings.reference;
        Indices all(m_n);
        std::iota(all.begin(), all.end(), std::size_t{0});
        return all;
    }

    /// Exact rotation of epoch 2 to epoch 1; the rest is small and linear.
    void align(const std::vector<Eigen::Vector2d>& first, const std::vector<Eigen::Vector2d>& second,
               Eigen::MatrixXd& covariance2)
    {
        const Indices   group   = candidates();
        Eigen::Vector2d centre1 = Eigen::Vector2d::Zero();
        Eigen::Vector2d centre2 = Eigen::Vector2d::Zero();
        for (const std::size_t p : group) {
            centre1 += first[p] / static_cast<double>(group.size());
            centre2 += second[p] / static_cast<double>(group.size());
        }
        double along = 0.0, across = 0.0, squares = 0.0;
        for (const std::size_t p : group) {
            const Eigen::Vector2d a = first[p] - centre1;
            const Eigen::Vector2d b = second[p] - centre2;
            along   += a.dot(b);
            across  += b.x() * a.y() - b.y() * a.x();
            squares += a.squaredNorm();
        }
        m_size = std::sqrt(squares / static_cast<double>(group.size()));
        const int count = parameterCount(m_settings.datum);
        if (count > 2) {
            if (!(m_size > 0.0)) throw DataException("All reference points are at one place.");
            m_rotation = std::atan2(across, along);
        }
        // Counterclockwise in the drawing, so that it undoes a clockwise rotation.
        Eigen::Matrix2d back;
        back << std::cos(m_rotation), -std::sin(m_rotation), std::sin(m_rotation), std::cos(m_rotation);
        for (std::size_t p = 0; p < m_n; ++p) {
            const Eigen::Vector2d a = first[p] - centre1;
            m_difference.segment<2>(at(p)) = back * (second[p] - centre2) - a;
            m_design.block<2, 2>(at(p), 0).setIdentity();
            if (count > 2) m_design.block<2, 1>(at(p), 2) = Eigen::Vector2d(a.y(), -a.x()) / m_size;
            if (count > 3) m_design.block<2, 1>(at(p), 3) = a / m_size;
        }
        for (std::size_t p = 0; p < m_n; ++p) {
            covariance2.middleRows<2>(at(p)) = (back * covariance2.middleRows<2>(at(p))).eval();
        }
        for (std::size_t p = 0; p < m_n; ++p) {
            covariance2.middleCols<2>(at(p)) =
                (covariance2.middleCols<2>(at(p)) * back.transpose()).eval();
        }
        m_out.centre                 = centre1;
        m_out.datum.head<2>()        = centre2 - centre1;
        m_out.datum(2)               = m_rotation;
    }

    void findFixed()
    {
        for (std::size_t p = 0; p < m_n; ++p) {
            const Eigen::Matrix2d c = m_covariance.block<2, 2>(at(p), at(p));
            m_fixed.push_back(c.isZero(0.0));
            const std::string name = "Point " + std::to_string(p + 1);
            if (m_fixed[p]) {
                if (m_settings.datum != EpochDatum::GIVEN) {
                    throw DataException(name + " is fixed in both epochs, they are in one system: "
                                        "use the given datum.");
                }
                if (m_difference.segment<2>(at(p)).norm() > SAME_POSITION) {
                    throw DataException(name + " is fixed, but it has other coordinates in the "
                                        "second epoch.");
                }
                m_difference.segment<2>(at(p)).setZero();
            } else if (!(c.determinant() > 0.0 && c(0, 0) > 0.0)) {
                throw DataException(name + ": the accuracy must be positive in every direction.");
            }
        }
    }

    double pValue(double statistic, int dimension) const
    {
        if (dimension < 1) return NOT_A_NUMBER;
        if (m_settings.dof < 1) return 1.0 - stats::chi2Cdf(statistic, dimension);
        if (!(statistic > 0.0)) return 1.0;
        // P(F(d, n) > x) = P(F(n, d) < 1 / x), without a loss of digits for a small one.
        return stats::fCdf(dimension / statistic, m_settings.dof, dimension);
    }

    void testPoint(std::size_t p, double lambda)
    {
        PointMovement& m = m_out.points[p];
        m.movement       = m_difference.segment<2>(at(p));
        m.covariance     = m_covariance.block<2, 2>(at(p), at(p));
        if (m_fixed[p]) {
            m.status     = PointStatus::FIXED;
            m.pValue     = NOT_A_NUMBER;
            m.detectable = NOT_A_NUMBER;
            return;
        }
        m.pValue     = pValue(m.movement.dot(m.covariance.inverse() * m.movement), 2);
        m.detectable = std::sqrt(lambda * m.covariance.selfadjointView<Eigen::Lower>()
                                              .eigenvalues().maxCoeff());
        m.status     = m.pValue < m_settings.significance ? PointStatus::MOVED : PointStatus::UNCLEAR;
    }

    double lambda() const { return noncentrality(m_settings.significance, m_settings.power, 2); }

    void testGiven()
    {
        const double found = lambda();
        for (std::size_t p = 0; p < m_n; ++p) testPoint(p, found);
        m_out.covariance = m_covariance;
        Indices group, calm;
        for (const std::size_t p : candidates()) {
            if (m_fixed[p]) continue;
            group.push_back(p);
            if (m_out.points[p].status == PointStatus::MOVED) m_out.removed.push_back(p);
            else calm.push_back(p);
        }
        m_out.congruence = fit(group).test;
        m_out.stable     = fit(calm).test;
        std::sort(m_out.removed.begin(), m_out.removed.end(), [&](std::size_t a, std::size_t b) {
            return m_out.points[a].pValue < m_out.points[b].pValue;
        });
    }

    Fit fit(const Indices& group) const
    {
        Fit f;
        const Eigen::Index u = m_design.cols();
        f.test.dimension     = static_cast<int>(2 * group.size()) - static_cast<int>(u);
        if (group.empty()) {
            f.test.pValue = NOT_A_NUMBER;
            return f;
        }
        Eigen::MatrixXd design(2 * group.size(), u);
        Eigen::VectorXd d(2 * group.size());
        for (std::size_t i = 0; i < group.size(); ++i) {
            design.middleRows<2>(at(i)) = m_design.middleRows<2>(at(group[i]));
            d.segment<2>(at(i))         = m_difference.segment<2>(at(group[i]));
        }
        // Free parameters may get any variance: the fit does not change, and the matrix is
        // regular also for free networks.
        Eigen::MatrixXd c        = submatrix(m_covariance, group, group);
        const double    variance = c.trace() / static_cast<double>(c.rows());
        c += variance * design * design.transpose();
        const Eigen::SelfAdjointEigenSolver<Eigen::MatrixXd> eigen(c);
        if (!(eigen.eigenvalues()(0) > MIN_EIGEN * eigen.eigenvalues()(c.rows() - 1))) {
            throw DataException("The covariance matrix of the movements is singular. Two free "
                                "networks need the datum \"rigid\", without measured distances "
                                "\"similarity\".");
        }
        f.weight = eigen.eigenvectors() * eigen.eigenvalues().cwiseInverse().asDiagonal()
                   * eigen.eigenvectors().transpose();
        f.projected = f.weight;
        if (u > 0) {
            const Eigen::MatrixXd normal = design.transpose() * f.weight * design;
            const Eigen::FullPivLU<Eigen::MatrixXd> lu(normal);
            if (!lu.isInvertible()) {
                throw DataException("The reference points do not determine the common system.");
            }
            const Eigen::MatrixXd inverse = lu.inverse();
            f.gain       = inverse * design.transpose() * f.weight;
            f.covariance = inverse - variance * Eigen::MatrixXd::Identity(u, u);
            f.parameters = f.gain * d;
            f.projected -= f.weight * design * f.gain;
        }
        f.force          = f.projected * d;
        f.test.statistic = std::max(0.0, d.dot(f.force));
        f.test.pValue    = pValue(f.test.statistic, f.test.dimension);
        return f;
    }

    /// Position in the group of the point whose omission lowers the statistic most.
    static std::size_t worst(const Fit& f)
    {
        std::size_t out  = 0;
        double      most = -1.0;
        for (std::size_t i = 0; at(i) < f.force.size(); ++i) {
            const Eigen::Matrix2d q = f.projected.block<2, 2>(at(i), at(i));
            const Eigen::Vector2d v = f.force.segment<2>(at(i));
            const double          drop = v.dot(q.completeOrthogonalDecomposition().solve(v));
            if (drop > most) {
                most = drop;
                out  = i;
            }
        }
        return out;
    }

    void fitDatum()
    {
        const Indices all     = candidates();
        const std::size_t least = minimumStable(m_settings.datum);
        if (all.size() < least) {
            throw DataException("The common system needs at least " + std::to_string(least)
                                + " reference points.");
        }
        Indices group    = all;
        Fit     f        = fit(group);
        m_out.congruence = f.test;
        while (f.test.pValue < m_settings.significance && group.size() > least) {
            const std::size_t i = worst(f);
            m_out.removed.push_back(group[i]);
            group.erase(group.begin() + static_cast<std::ptrdiff_t>(i));
            f = fit(group);
        }
        m_out.stable      = f.test;
        m_out.stableFound = !(f.test.pValue < m_settings.significance);
        if (!m_out.stableFound) {
            m_out.removed.clear();
            group = all;
            f     = fit(group);
        }

        // Movements relative to the stable points, with the errors of the fit.
        Eigen::MatrixXd transfer = Eigen::MatrixXd::Identity(at(m_n), at(m_n));
        for (std::size_t i = 0; i < group.size(); ++i) {
            transfer.middleCols<2>(at(group[i])) -= m_design * f.gain.middleCols<2>(at(i));
        }
        m_difference = (transfer * m_difference).eval();
        m_covariance = (transfer * m_covariance * transfer.transpose()).eval();
        m_covariance = (0.5 * (m_covariance + m_covariance.transpose())).eval();
        m_out.covariance = m_covariance;

        const double found = lambda();
        for (std::size_t p = 0; p < m_n; ++p) testPoint(p, found);
        if (m_out.stableFound) {
            for (const std::size_t p : group) m_out.points[p].status = PointStatus::STABLE;
        }

        const Eigen::Index u = m_design.cols();
        for (Eigen::Index k = 0; k < 4; ++k) {
            const double unit = k < 2 ? 1.0 : m_size;
            if (k >= u) continue;
            m_out.datum(k)     += f.parameters(k) / unit;
            m_out.sigmaDatum(k) = std::sqrt(std::max(0.0, f.covariance(k, k))) / unit;
        }
    }
};

} // namespace

EpochComparison compareEpochs(const std::vector<Eigen::Vector2d>& first,
                              const std::vector<Eigen::Vector2d>& second,
                              const Eigen::MatrixXd& covariance1, const Eigen::MatrixXd& covariance2,
                              const EpochSettings& settings)
{
    return Comparison(first, second, covariance1, covariance2, settings).run();
}

} // namespace loki::geodesy
