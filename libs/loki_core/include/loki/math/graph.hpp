#pragma once

#include <cstddef>
#include <vector>

namespace loki::math {

/// @brief Edge of a graph; several edges between the same two nodes are allowed.
struct GraphEdge {
    std::size_t from;
    std::size_t to;
    double      length;     ///< Not negative.
};

/// @brief One edge of a route.
struct RouteStep {
    std::size_t edge;       ///< Index of the edge.
    bool        forward;    ///< True = passed in the direction from -> to.
};

/// @brief Edges in the order in which they are passed.
using Route = std::vector<RouteStep>;

/**
 * @brief Number of the connected component of every node, from 0 in the order of the nodes.
 * @throws DataException if an edge has a node outside of nodeCount.
 */
[[nodiscard]] std::vector<std::size_t> connectedComponents(std::size_t                   nodeCount,
                                                           const std::vector<GraphEdge>& edges);

/// @brief Shortest routes from one node to all the others (Dijkstra).
class ShortestRoutes {
public:

    /**
     * @brief Finds the routes from `source`.
     * @param edges Must outlive this object.
     * @throws DataException if a node is outside of nodeCount or a length is negative.
     */
    ShortestRoutes(std::size_t nodeCount, const std::vector<GraphEdge>& edges, std::size_t source);

    /// @brief Length of the route to a node, infinity if there is none.
    [[nodiscard]] double distance(std::size_t node) const { return m_distance[node]; }

    /// @brief Route from the source to a node, empty for the source itself.
    /// @throws DataException if there is no route.
    [[nodiscard]] Route route(std::size_t node) const;

private:
    const std::vector<GraphEdge>& m_edges;
    std::vector<double>           m_distance;
    std::vector<std::size_t>      m_edgeTo;    // edge by which the route enters the node
};

/**
 * @brief Independent closed loops of the graph, as short as possible (Horton's method).
 *
 * Their number is edges - nodes + components: every other closed loop is a combination of them.
 * Two edges between the same nodes are a loop too, an edge from a node to itself is not allowed.
 *
 * @return Loops from the shortest one.
 * @throws DataException for wrong nodes, lengths or an edge from a node to itself.
 */
[[nodiscard]] std::vector<Route> shortestLoops(std::size_t                   nodeCount,
                                               const std::vector<GraphEdge>& edges);

} // namespace loki::math
