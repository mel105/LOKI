#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <loki/core/exceptions.hpp>
#include <loki/math/graph.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <random>
#include <set>
#include <utility>
#include <vector>

using namespace loki;
using namespace loki::math;
using Catch::Matchers::WithinAbs;

namespace {

double lengthOf(const Route& r, const std::vector<GraphEdge>& edges)
{
    double sum = 0.0;
    for (const RouteStep& s : r) sum += edges[s.edge].length;
    return sum;
}

/// Checks that the steps follow one another and returns the last node.
std::size_t follow(const Route& r, const std::vector<GraphEdge>& edges, std::size_t node)
{
    for (const RouteStep& s : r) {
        const GraphEdge& e = edges[s.edge];
        REQUIRE(node == (s.forward ? e.from : e.to));
        node = s.forward ? e.to : e.from;
    }
    return node;
}

std::size_t startOf(const Route& r, const std::vector<GraphEdge>& edges)
{
    return r.front().forward ? edges[r.front().edge].from : edges[r.front().edge].to;
}

/// Smallest total length of independent loops, found from all loops of a small graph.
double bruteForce(std::size_t nodeCount, const std::vector<GraphEdge>& edges, std::size_t loops)
{
    // A set of edges with an even degree of every node is a sum of loops.
    std::vector<std::pair<double, std::uint32_t>> sets;
    for (std::uint32_t mask = 1; mask < (1U << edges.size()); ++mask) {
        std::vector<int> degree(nodeCount, 0);
        double           length = 0.0;
        for (std::size_t i = 0; i < edges.size(); ++i) {
            if (((mask >> i) & 1U) == 0) continue;
            ++degree[edges[i].from];
            ++degree[edges[i].to];
            length += edges[i].length;
        }
        bool even = true;
        for (const int d : degree) even = even && d % 2 == 0;
        if (even) sets.emplace_back(length, mask);
    }
    std::sort(sets.begin(), sets.end());
    std::vector<std::uint32_t> basis;
    double                     total = 0.0;
    for (auto [length, mask] : sets) {
        for (const std::uint32_t b : basis) mask = std::min(mask, mask ^ b);
        if (mask == 0) continue;
        basis.push_back(mask);
        std::sort(basis.rbegin(), basis.rend());
        total += length;
        if (basis.size() == loops) break;
    }
    return total;
}

} // namespace

TEST_CASE("graph: components and shortest routes", "[graph]")
{
    // 0 - 1 - 2 with a long direct edge 0 - 2, and a separate pair 3 - 4.
    const std::vector<GraphEdge> edges{{0, 1, 1.0}, {2, 1, 1.5}, {0, 2, 4.0}, {4, 3, 2.0}};
    const auto component = connectedComponents(6, edges);
    CHECK(component == std::vector<std::size_t>{0, 0, 0, 1, 1, 2});

    const ShortestRoutes routes(6, edges, 0);
    CHECK_THAT(routes.distance(2), WithinAbs(2.5, 1e-15));
    CHECK(routes.distance(3) == std::numeric_limits<double>::infinity());
    CHECK(routes.route(0).empty());
    const Route r = routes.route(2);
    REQUIRE(r.size() == 2);
    CHECK(follow(r, edges, 0) == 2);
    CHECK(r[0].forward);
    CHECK_FALSE(r[1].forward);
    CHECK_THROWS_AS(routes.route(4), DataException);
}

TEST_CASE("graph: loops of simple networks", "[graph]")
{
    SECTION("a tree has none")
    {
        CHECK(shortestLoops(4, {{0, 1, 1.0}, {1, 2, 1.0}, {1, 3, 1.0}}).empty());
        CHECK(shortestLoops(0, {}).empty());
        CHECK(shortestLoops(3, {}).empty());
    }
    SECTION("two edges between the same nodes are a loop")
    {
        const std::vector<GraphEdge> edges{{0, 1, 1.0}, {1, 0, 1.0}};
        const auto                   loops = shortestLoops(2, edges);
        REQUIRE(loops.size() == 1);
        CHECK(loops[0].size() == 2);
        const std::size_t start = startOf(loops[0], edges);
        CHECK(follow(loops[0], edges, start) == start);
    }
    SECTION("cells of a square grid, not the large loops around them")
    {
        constexpr std::size_t  N = 5;
        std::vector<GraphEdge> edges;
        for (std::size_t r = 0; r < N; ++r) {
            for (std::size_t c = 0; c < N; ++c) {
                if (c + 1 < N) edges.push_back({r * N + c, r * N + c + 1, 1.0});
                if (r + 1 < N) edges.push_back({r * N + c, (r + 1) * N + c, 1.0});
            }
        }
        const auto loops = shortestLoops(N * N, edges);
        REQUIRE(loops.size() == (N - 1) * (N - 1));
        for (const Route& l : loops) CHECK(l.size() == 4);
    }
}

TEST_CASE("graph: loops of random networks are the shortest independent ones", "[graph]")
{
    std::mt19937                           gen(7);
    std::uniform_int_distribution<int>     node(0, 6);
    std::uniform_real_distribution<double> length(0.5, 5.0);
    for (int trial = 0; trial < 60; ++trial) {
        std::vector<GraphEdge> edges;
        while (edges.size() < 12) {
            const auto a = static_cast<std::size_t>(node(gen));
            const auto b = static_cast<std::size_t>(node(gen));
            // Every third network has equal lengths.
            if (a != b) edges.push_back({a, b, trial % 3 == 0 ? 1.0 : length(gen)});
        }
        const auto                  component = connectedComponents(7, edges);
        const std::set<std::size_t> parts(component.begin(), component.end());
        const auto                  loops = shortestLoops(7, edges);
        REQUIRE(loops.size() == edges.size() + parts.size() - 7);
        double total = 0.0;
        for (const Route& l : loops) {
            const std::size_t start = startOf(l, edges);
            CHECK(follow(l, edges, start) == start);
            total += lengthOf(l, edges);
        }
        CHECK_THAT(total, WithinAbs(bruteForce(7, edges, loops.size()), 1e-9));
    }
}

TEST_CASE("graph: wrong input", "[graph]")
{
    CHECK_THROWS_AS(connectedComponents(2, {{0, 2, 1.0}}), DataException);
    CHECK_THROWS_AS(shortestLoops(2, {{0, 1, -1.0}}), DataException);
    CHECK_THROWS_AS(shortestLoops(2, {{1, 1, 1.0}}), DataException);
    const std::vector<GraphEdge> edges{{0, 1, 1.0}};
    CHECK_THROWS_AS(ShortestRoutes(2, edges, 5), DataException);
}
