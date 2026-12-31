#include <loki/math/graph.hpp>

#include <loki/core/exceptions.hpp>

#include <algorithm>
#include <cstdint>
#include <functional>
#include <limits>
#include <queue>
#include <utility>

using namespace loki;

namespace loki::math {

namespace {

constexpr std::size_t NO_EDGE   = std::numeric_limits<std::size_t>::max();
constexpr std::size_t WORD_BITS = 64;

void checkEdges(std::size_t nodeCount, const std::vector<GraphEdge>& edges)
{
    for (const GraphEdge& e : edges) {
        if (e.from >= nodeCount || e.to >= nodeCount) {
            throw DataException("Graph: an edge has a node that does not exist.");
        }
        if (!(e.length >= 0.0)) throw DataException("Graph: the length of an edge is negative.");
    }
}

/// Edges of every node.
std::vector<std::vector<std::size_t>> incidence(std::size_t                   nodeCount,
                                                const std::vector<GraphEdge>& edges)
{
    std::vector<std::vector<std::size_t>> out(nodeCount);
    for (std::size_t i = 0; i < edges.size(); ++i) {
        out[edges[i].from].push_back(i);
        if (edges[i].to != edges[i].from) out[edges[i].to].push_back(i);
    }
    return out;
}

/// Set of edges; the sum of two sets has the edges that are in just one of them.
class EdgeSet {
public:
    explicit EdgeSet(std::size_t edgeCount) : m_words((edgeCount + WORD_BITS - 1) / WORD_BITS, 0) {}

    void flip(std::size_t i) { m_words[i / WORD_BITS] ^= std::uint64_t{1} << (i % WORD_BITS); }

    [[nodiscard]] bool has(std::size_t i) const
    {
        return ((m_words[i / WORD_BITS] >> (i % WORD_BITS)) & 1U) != 0;
    }

    void add(const EdgeSet& other)
    {
        for (std::size_t i = 0; i < m_words.size(); ++i) m_words[i] ^= other.m_words[i];
    }

    /// Lowest edge of the set, NO_EDGE if it is empty.
    [[nodiscard]] std::size_t first() const
    {
        for (std::size_t w = 0; w < m_words.size(); ++w) {
            if (m_words[w] == 0) continue;
            std::size_t bit = 0;
            while (((m_words[w] >> bit) & 1U) == 0) ++bit;
            return w * WORD_BITS + bit;
        }
        return NO_EDGE;
    }

private:
    std::vector<std::uint64_t> m_words;
};

/// Loop: source -> edge.from, the edge, edge.to -> source, without a common part of the two routes.
Route closeLoop(const ShortestRoutes& routes, const std::vector<GraphEdge>& edges, std::size_t edge)
{
    Route       out    = routes.route(edges[edge].from);
    const Route back   = routes.route(edges[edge].to);
    std::size_t common = 0;
    while (common < out.size() && common < back.size() && out[common].edge == back[common].edge) {
        ++common;
    }
    out.erase(out.begin(), out.begin() + static_cast<std::ptrdiff_t>(common));
    out.push_back({edge, true});
    for (std::size_t i = back.size(); i > common; --i) {
        out.push_back({back[i - 1].edge, !back[i - 1].forward});
    }
    return out;
}

struct LoopCandidate {
    double length;
    Route  route;
};

} // namespace

std::vector<std::size_t> connectedComponents(std::size_t                   nodeCount,
                                             const std::vector<GraphEdge>& edges)
{
    checkEdges(nodeCount, edges);
    const auto               edgesOf = incidence(nodeCount, edges);
    std::vector<std::size_t> component(nodeCount, NO_EDGE);
    std::size_t              count = 0;
    for (std::size_t start = 0; start < nodeCount; ++start) {
        if (component[start] != NO_EDGE) continue;
        std::vector<std::size_t> open{start};
        component[start] = count;
        while (!open.empty()) {
            const std::size_t node = open.back();
            open.pop_back();
            for (const std::size_t i : edgesOf[node]) {
                const std::size_t next = edges[i].from == node ? edges[i].to : edges[i].from;
                if (component[next] != NO_EDGE) continue;
                component[next] = count;
                open.push_back(next);
            }
        }
        ++count;
    }
    return component;
}

ShortestRoutes::ShortestRoutes(std::size_t nodeCount, const std::vector<GraphEdge>& edges,
                               std::size_t source)
    : m_edges(edges)
    , m_distance(nodeCount, std::numeric_limits<double>::infinity())
    , m_edgeTo(nodeCount, NO_EDGE)
{
    checkEdges(nodeCount, edges);
    if (source >= nodeCount) throw DataException("Graph: the first node does not exist.");
    const auto edgesOf = incidence(nodeCount, edges);
    using Item = std::pair<double, std::size_t>;
    std::priority_queue<Item, std::vector<Item>, std::greater<>> open;
    std::vector<bool>                                            done(nodeCount, false);
    m_distance[source] = 0.0;
    open.emplace(0.0, source);
    while (!open.empty()) {
        const std::size_t node = open.top().second;
        open.pop();
        if (done[node]) continue;
        done[node] = true;
        for (const std::size_t i : edgesOf[node]) {
            const std::size_t next     = edges[i].from == node ? edges[i].to : edges[i].from;
            const double      distance = m_distance[node] + edges[i].length;
            if (done[next] || !(distance < m_distance[next])) continue;
            m_distance[next] = distance;
            m_edgeTo[next]   = i;
            open.emplace(distance, next);
        }
    }
}

Route ShortestRoutes::route(std::size_t node) const
{
    if (m_distance[node] == std::numeric_limits<double>::infinity()) {
        throw DataException("Graph: the two nodes are not connected.");
    }
    Route out;
    while (m_edgeTo[node] != NO_EDGE) {
        const std::size_t i       = m_edgeTo[node];
        const bool        forward = m_edges[i].to == node;
        out.push_back({i, forward});
        node = forward ? m_edges[i].from : m_edges[i].to;
    }
    std::reverse(out.begin(), out.end());
    return out;
}

std::vector<Route> shortestLoops(std::size_t nodeCount, const std::vector<GraphEdge>& edges)
{
    const std::vector<std::size_t> component = connectedComponents(nodeCount, edges);
    for (const GraphEdge& e : edges) {
        if (e.from == e.to) throw DataException("Graph: an edge starts and ends in the same node.");
    }
    const std::size_t components =
        component.empty() ? 0 : *std::max_element(component.begin(), component.end()) + 1;
    const std::size_t          loopCount = edges.size() + components - nodeCount;
    std::vector<bool>          started(components, false);
    std::vector<LoopCandidate> candidates;
    for (std::size_t node = 0; node < nodeCount; ++node) {
        const ShortestRoutes routes(nodeCount, edges, node);
        // All loops of one node of each component are enough to form any other loop.
        const bool all = !started[component[node]];
        started[component[node]] = true;
        for (std::size_t i = 0; i < edges.size(); ++i) {
            if (component[edges[i].from] != component[node]) continue;
            Route loop = closeLoop(routes, edges, i);
            // The edge is on one of the two routes.
            if (loop.size() < 2 || (loop.size() == 2 && loop[0].edge == loop[1].edge)) continue;
            const RouteStep&  first = loop.front();
            const std::size_t start = first.forward ? edges[first.edge].from : edges[first.edge].to;
            // Another node gives the same loop in full.
            if (!all && start != node) continue;
            double length = 0.0;
            for (const RouteStep& s : loop) length += edges[s.edge].length;
            candidates.push_back({length, std::move(loop)});
        }
    }
    std::stable_sort(candidates.begin(), candidates.end(),
                     [](const LoopCandidate& a, const LoopCandidate& b) {
                         return a.length != b.length ? a.length < b.length
                                                     : a.route.size() < b.route.size();
                     });

    // A loop is taken when it is not a sum of the shorter ones (elimination modulo 2).
    std::vector<Route>       out;
    std::vector<EdgeSet>     reduced;
    std::vector<std::size_t> pivots;
    for (LoopCandidate& c : candidates) {
        if (out.size() == loopCount) break;
        EdgeSet set(edges.size());
        for (const RouteStep& s : c.route) set.flip(s.edge);
        for (std::size_t k = 0; k < reduced.size(); ++k) {
            if (set.has(pivots[k])) set.add(reduced[k]);
        }
        const std::size_t pivot = set.first();
        if (pivot == NO_EDGE) continue;
        pivots.push_back(pivot);
        reduced.push_back(std::move(set));
        out.push_back(std::move(c.route));
    }
    return out;
}

} // namespace loki::math
