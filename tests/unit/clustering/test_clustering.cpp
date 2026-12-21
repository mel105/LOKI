#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <loki/clustering/dbscan.hpp>
#include <loki/clustering/kMeans.hpp>

#include <loki_test/synthetic.hpp>

#include <Eigen/Dense>

#include <set>
#include <vector>

using namespace loki;
using namespace loki::clustering;
using Catch::Matchers::WithinAbs;

namespace {

constexpr int PER_BLOB = 100;

// Three well separated 2-D Gaussian blobs (sigma 0.2, centres 5 apart).
Eigen::MatrixXd threeBlobs()
{
    const double cx[3] = {0.0, 5.0, 0.0};
    const double cy[3] = {0.0, 0.0, 5.0};
    Eigen::MatrixXd X(3 * PER_BLOB, 2);
    for (int b = 0; b < 3; ++b) {
        const auto nx = loki::test::whiteNoise(PER_BLOB, 0.2, 100U + static_cast<unsigned>(b));
        const auto ny = loki::test::whiteNoise(PER_BLOB, 0.2, 200U + static_cast<unsigned>(b));
        for (int i = 0; i < PER_BLOB; ++i) {
            X(b * PER_BLOB + i, 0) = cx[b] + nx[static_cast<std::size_t>(i)];
            X(b * PER_BLOB + i, 1) = cy[b] + ny[static_cast<std::size_t>(i)];
        }
    }
    return X;
}

// Every blob maps to exactly one label and different blobs to different labels.
void requireBlobsSeparated(const std::vector<int>& labels)
{
    std::set<int> used;
    for (int b = 0; b < 3; ++b) {
        const int l = labels[static_cast<std::size_t>(b * PER_BLOB)];
        REQUIRE(l >= 0);
        for (int i = 0; i < PER_BLOB; ++i) {
            REQUIRE(labels[static_cast<std::size_t>(b * PER_BLOB + i)] == l);
        }
        used.insert(l);
    }
    REQUIRE(used.size() == 3);
}

} // namespace

TEST_CASE("KMeans: fixed k = 3 separates three blobs", "[clustering][kmeans]")
{
    KMeansClusteringConfig cfg;
    cfg.k = 3;
    KMeans km(cfg);
    const auto labels = km.fit(threeBlobs());
    REQUIRE(labels.size() == 3 * PER_BLOB);
    requireBlobsSeparated(labels);
    REQUIRE(km.centroids().rows() == 3);
    REQUIRE(km.silhouetteScore() > 0.8);
    REQUIRE(km.inertia() > 0.0);
}

TEST_CASE("KMeans: automatic k selects 3", "[clustering][kmeans]")
{
    KMeansClusteringConfig cfg;
    cfg.k    = 0;
    cfg.kMin = 2;
    cfg.kMax = 6;
    KMeans km(cfg);
    const auto labels = km.fit(threeBlobs());
    REQUIRE(km.kSelected() == 3);
    requireBlobsSeparated(labels);
}

TEST_CASE("KMeans: centroids are close to blob centres", "[clustering][kmeans]")
{
    KMeansClusteringConfig cfg;
    cfg.k = 3;
    KMeans km(cfg);
    const auto labels = km.fit(threeBlobs());
    const auto& c = km.centroids();
    const int l0 = labels[0];
    REQUIRE_THAT(c(l0, 0), WithinAbs(0.0, 0.1));
    REQUIRE_THAT(c(l0, 1), WithinAbs(0.0, 0.1));
}

TEST_CASE("Dbscan: finds three clusters and flags a far point as noise", "[clustering][dbscan]")
{
    Eigen::MatrixXd X = threeBlobs();
    X.conservativeResize(X.rows() + 1, Eigen::NoChange);
    X(X.rows() - 1, 0) = 20.0;
    X(X.rows() - 1, 1) = 20.0;

    DbscanClusteringConfig cfg;
    cfg.eps    = 0.5;
    cfg.minPts = 5;
    Dbscan db(cfg);
    const auto labels = db.fit(X);

    REQUIRE(db.nClusters() == 3);
    REQUIRE(db.nNoise() >= 1);
    REQUIRE(labels.back() == -1);
    requireBlobsSeparated(labels);
}

TEST_CASE("Dbscan: automatic eps still separates blobs", "[clustering][dbscan]")
{
    DbscanClusteringConfig cfg;
    cfg.eps = 0.0;
    Dbscan db(cfg);
    const auto labels = db.fit(threeBlobs());
    REQUIRE(db.effectiveEps() > 0.0);
    REQUIRE(db.nClusters() == 3);
    requireBlobsSeparated(labels);
}
