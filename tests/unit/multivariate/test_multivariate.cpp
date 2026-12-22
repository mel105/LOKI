#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <loki/multivariate/mahalanobis.hpp>
#include <loki/multivariate/multivariateResult.hpp>
#include <loki/multivariate/multivariateSeries.hpp>
#include <loki/multivariate/pca.hpp>
#include <loki/multivariate/var.hpp>

#include <loki_test/synthetic.hpp>

#include <Eigen/Dense>

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

using namespace loki;
using namespace loki::multivariate;
using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinRel;

namespace {

MultivariateSeries makeSeries(const Eigen::MatrixXd& data)
{
    std::vector<::TimeStamp> ts;
    std::vector<std::string> names;
    for (Eigen::Index i = 0; i < data.rows(); ++i) {
        ts.push_back(::TimeStamp::fromMjd(loki::test::BASE_MJD + static_cast<double>(i)));
    }
    for (Eigen::Index j = 0; j < data.cols(); ++j) {
        names.push_back("ch" + std::to_string(j));
    }
    return MultivariateSeries(data, ts, names);
}

// x2 = 2 * x1 + small noise, x3 independent small noise.
Eigen::MatrixXd correlatedData(int n)
{
    const auto a = loki::test::whiteNoise(static_cast<std::size_t>(n), 1.0,  1U);
    const auto b = loki::test::whiteNoise(static_cast<std::size_t>(n), 0.05, 2U);
    const auto c = loki::test::whiteNoise(static_cast<std::size_t>(n), 0.05, 3U);
    Eigen::MatrixXd X(n, 3);
    for (int i = 0; i < n; ++i) {
        const auto k = static_cast<std::size_t>(i);
        X(i, 0) = a[k];
        X(i, 1) = 2.0 * a[k] + b[k];
        X(i, 2) = c[k];
    }
    return X;
}

} // namespace

TEST_CASE("Pca: dominant direction of perfectly correlated channels", "[multivariate][pca]")
{
    MultivariatePcaConfig cfg;
    cfg.nComponents = 3;
    const auto r = Pca(cfg).compute(makeSeries(correlatedData(2000)));
    REQUIRE(r.nComponents == 3);
    REQUIRE(r.nObs == 2000);
    REQUIRE(r.nChannels == 3);
    REQUIRE(r.explainedVarRatio(0) > 0.99);

    // First loading is +-(1, 2, 0) / sqrt(5).
    const double s = (r.loadings(0, 0) > 0.0) ? 1.0 : -1.0;
    REQUIRE_THAT(s * r.loadings(0, 0), WithinAbs(1.0 / std::sqrt(5.0), 0.01));
    REQUIRE_THAT(s * r.loadings(1, 0), WithinAbs(2.0 / std::sqrt(5.0), 0.01));
    REQUIRE_THAT(r.loadings(2, 0), WithinAbs(0.0, 0.02));
}

TEST_CASE("Pca: loadings orthonormal and cumulative variance ends at 1", "[multivariate][pca]")
{
    MultivariatePcaConfig cfg;
    cfg.nComponents = 3;
    const auto r = Pca(cfg).compute(makeSeries(correlatedData(1000)));
    const Eigen::MatrixXd g = r.loadings.transpose() * r.loadings;
    REQUIRE((g - Eigen::MatrixXd::Identity(3, 3)).cwiseAbs().maxCoeff() < 1.0e-9);
    REQUIRE_THAT(r.cumulativeVar(2), WithinAbs(1.0, 1.0e-9));
    for (Eigen::Index i = 1; i < r.explainedVar.size(); ++i) {
        REQUIRE(r.explainedVar(i) <= r.explainedVar(i - 1));
    }
}

TEST_CASE("Pca: automatic component count honours variance threshold", "[multivariate][pca]")
{
    MultivariatePcaConfig cfg;
    cfg.nComponents       = 0;
    cfg.varianceThreshold = 0.95;
    const auto r = Pca(cfg).compute(makeSeries(correlatedData(1000)));
    REQUIRE(r.nComponents == 1);
}

TEST_CASE("Mahalanobis: injected multivariate outliers are flagged", "[multivariate][mahalanobis]")
{
    Eigen::MatrixXd X = correlatedData(500);
    // Consistent with each channel alone, but breaks the x2 = 2*x1 relation.
    X(100, 0) =  1.0;  X(100, 1) = -2.0;
    X(300, 0) = -1.5;  X(300, 1) =  3.0;

    for (bool robust : {false, true}) {
        MultivariateMahalanobisConfig cfg;
        cfg.robust            = robust;
        cfg.significanceLevel = 0.001;
        const auto r = Mahalanobis(cfg).compute(makeSeries(X));
        INFO("robust=" << robust);
        REQUIRE(r.distances.size() == 500);
        REQUIRE(r.isOutlier[100]);
        REQUIRE(r.isOutlier[300]);
        REQUIRE(r.nOutliers <= 5);
        REQUIRE(r.chi2Critical > 0.0);
    }
}

TEST_CASE("Var: recovers VAR(1) coefficients and Granger direction", "[multivariate][var]")
{
    // y1[t] = 0.5 y1[t-1] + e1;  y2[t] = 0.8 y1[t-1] + 0.2 y2[t-1] + e2
    constexpr int N = 3000;
    const auto e1 = loki::test::whiteNoise(N, 1.0, 21U);
    const auto e2 = loki::test::whiteNoise(N, 1.0, 22U);
    Eigen::MatrixXd Y = Eigen::MatrixXd::Zero(N, 2);
    for (int t = 1; t < N; ++t) {
        const auto k = static_cast<std::size_t>(t);
        Y(t, 0) = 0.5 * Y(t - 1, 0) + e1[k];
        Y(t, 1) = 0.8 * Y(t - 1, 0) + 0.2 * Y(t - 1, 1) + e2[k];
    }

    MultivariateVarConfig cfg;
    cfg.maxOrder       = 4;
    cfg.orderCriterion = "bic";
    const auto r = Var(cfg).compute(makeSeries(Y));
    REQUIRE(r.order == 1);
    REQUIRE(r.coefficients.size() == 1);

    const Eigen::MatrixXd& A = r.coefficients[0];
    REQUIRE_THAT(A(0, 0), WithinAbs(0.5, 0.05));
    REQUIRE_THAT(A(0, 1), WithinAbs(0.0, 0.05));
    REQUIRE_THAT(A(1, 0), WithinAbs(0.8, 0.05));
    REQUIRE_THAT(A(1, 1), WithinAbs(0.2, 0.05));

    bool checked12 = false;
    bool checked21 = false;
    for (const auto& g : r.granger) {
        if (g.fromChannel == 0 && g.toChannel == 1) {
            REQUIRE(g.significant);
            checked12 = true;
        }
        if (g.fromChannel == 1 && g.toChannel == 0) {
            REQUIRE_FALSE(g.significant);
            checked21 = true;
        }
    }
    REQUIRE(checked12);
    REQUIRE(checked21);
}

TEST_CASE("Mahalanobis: false alarm rate on clean data matches alpha", "[multivariate][mahalanobis]")
{
    // Independent N(0,1) channels: D^2 ~ chi^2(3). Expected flags = alpha * n.
    constexpr int N = 4000;
    constexpr double ALPHA = 0.01;
    Eigen::MatrixXd X(N, 3);
    for (int j = 0; j < 3; ++j) {
        const auto v = loki::test::whiteNoise(N, 1.0, 40U + static_cast<unsigned>(j));
        for (int i = 0; i < N; ++i) {
            X(i, j) = v[static_cast<std::size_t>(i)];
        }
    }
    for (bool robust : {false, true}) {
        MultivariateMahalanobisConfig cfg;
        cfg.robust            = robust;
        cfg.significanceLevel = ALPHA;
        const auto r = Mahalanobis(cfg).compute(makeSeries(X));
        INFO("robust=" << robust << " nOutliers=" << r.nOutliers);
        REQUIRE(r.nOutliers > static_cast<int>(0.5 * ALPHA * N));
        REQUIRE(r.nOutliers < static_cast<int>(2.0 * ALPHA * N));
    }
}
