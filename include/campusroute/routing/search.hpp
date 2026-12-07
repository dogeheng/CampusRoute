#pragma once

#include "campusroute/routing/cost.hpp"

#include <algorithm>
#include <cmath>
#include <concepts>
#include <expected>
#include <format>
#include <limits>
#include <optional>
#include <queue>
#include <ranges>
#include <type_traits>
#include <utility>
#include <vector>

namespace campusroute::routing {

struct zero_heuristic {
    [[nodiscard]] constexpr double operator()(graph::NodeId, graph::NodeId) const noexcept { return 0.0; }
};

template <class Heuristic>
concept node_heuristic = std::invocable<const Heuristic&, graph::NodeId, graph::NodeId> &&
    std::convertible_to<std::invoke_result_t<const Heuristic&, graph::NodeId, graph::NodeId>, double>;

namespace detail {

struct frontier_entry {
    double distance{};
    double priority{};
    graph::NodeId node{};
};

struct frontier_compare {
    [[nodiscard]] bool operator()(const frontier_entry& left, const frontier_entry& right) const noexcept {
        if (left.priority != right.priority) {
            return left.priority > right.priority;
        }
        return left.node.value() > right.node.value();
    }
};

[[nodiscard]] inline std::optional<RoutingError> validate_request(const graph::Graph& graph, graph::NodeId start,
                                                                 graph::NodeId goal, const RouteOptions& options) {
    const auto in_range = [&](graph::NodeId node) noexcept {
        return node.valid() && node.value() < graph.location_count();
    };
    if (!in_range(start)) {
        return RoutingError{
            .code = routing_error_code::unknown_node,
            .message = std::format("start node index {} is not in the graph", start.value()),
        };
    }
    if (!in_range(goal)) {
        return RoutingError{
            .code = routing_error_code::unknown_node,
            .message = std::format("goal node index {} is not in the graph", goal.value()),
        };
    }
    if (!(options.walking_speed_mps > 0.0) || !std::isfinite(options.walking_speed_mps)) {
        return RoutingError{
            .code = routing_error_code::invalid_options,
            .message = "walking_speed_mps must be positive and finite",
        };
    }
    if (!(options.stair_speed_mps > 0.0) || !std::isfinite(options.stair_speed_mps)) {
        return RoutingError{
            .code = routing_error_code::invalid_options,
            .message = "stair_speed_mps must be positive and finite",
        };
    }
    if (!(options.elevator_speed_mps > 0.0) || !std::isfinite(options.elevator_speed_mps)) {
        return RoutingError{
            .code = routing_error_code::invalid_options,
            .message = "elevator_speed_mps must be positive and finite",
        };
    }
    if (!(options.elevator_wait_s >= 0.0) || !std::isfinite(options.elevator_wait_s)) {
        return RoutingError{
            .code = routing_error_code::invalid_options,
            .message = "elevator_wait_s must be non-negative and finite",
        };
    }
    return std::nullopt;
}

}  // namespace detail

// A* over the graph's CSR adjacency. The heuristic receives (node, goal) and
// must be admissible and consistent; the default zero heuristic therefore
// makes this function behave exactly like Dijkstra.
template <node_heuristic Heuristic = zero_heuristic>
std::expected<Route, RoutingError> astar(const graph::Graph& graph, graph::NodeId start, graph::NodeId goal,
                                          RouteOptions options = {}, Heuristic heuristic = {}) {
    if (auto error = detail::validate_request(graph, start, goal, options); error.has_value()) {
        return std::unexpected(std::move(*error));
    }
    if (start == goal) {
        return Route{.nodes = {start}, .edges = {}, .cost = 0.0, .stats = {}};
    }

    const auto evaluate = [&](graph::NodeId node) -> std::optional<double> {
        const double value = static_cast<double>(heuristic(node, goal));
        if (!std::isfinite(value) || value < 0.0) {
            return std::nullopt;
        }
        return value;
    };

    const auto start_estimate = evaluate(start);
    if (!start_estimate.has_value()) {
        return std::unexpected(RoutingError{
            .code = routing_error_code::invalid_options,
            .message = "heuristic must return a finite, non-negative estimate",
        });
    }

    const std::size_t node_count = graph.location_count();
    const double infinity = std::numeric_limits<double>::infinity();
    std::vector<double> distance(node_count, infinity);
    std::vector<graph::EdgeId> previous(node_count);

    using frontier_type = std::priority_queue<detail::frontier_entry, std::vector<detail::frontier_entry>,
                                              detail::frontier_compare>;
    frontier_type frontier;

    distance[start.value()] = 0.0;
    frontier.push({.distance = 0.0, .priority = *start_estimate, .node = start});

    std::size_t expanded = 0;
    std::size_t peak = frontier.size();

    while (!frontier.empty()) {
        const detail::frontier_entry current = frontier.top();
        frontier.pop();

        // Lazy deletion: skip the stale copies left behind by relaxations.
        if (current.distance > distance[current.node.value()]) {
            continue;
        }
        ++expanded;

        if (current.node == goal) {
            std::vector<graph::EdgeId> edges;
            std::vector<graph::NodeId> nodes{goal};
            graph::NodeId cursor = goal;
            while (cursor != start) {
                const graph::EdgeId edge = previous[cursor.value()];
                if (!edge.valid()) {
                    return std::unexpected(RoutingError{
                        .code = routing_error_code::no_path,
                        .message = "predecessor chain is incomplete",
                    });
                }
                edges.push_back(edge);
                cursor = graph.source(edge);
                nodes.push_back(cursor);
            }
            std::ranges::reverse(edges);
            std::ranges::reverse(nodes);
            return Route{
                .nodes = std::move(nodes),
                .edges = std::move(edges),
                .cost = distance[goal.value()],
                .stats = SearchStats{.expanded = expanded, .frontier_peak = peak},
            };
        }

        for (const graph::EdgeId edge : graph.out_edges(current.node)) {
            const std::optional<double> cost = edge_cost(graph, edge, options);
            if (!cost.has_value()) {
                continue;
            }

            const graph::NodeId next = graph.target(edge);
            const double next_distance = current.distance + *cost;
            if (!(next_distance < distance[next.value()])) {
                continue;
            }

            const auto estimate = evaluate(next);
            if (!estimate.has_value()) {
                return std::unexpected(RoutingError{
                    .code = routing_error_code::invalid_options,
                    .message = "heuristic must return a finite, non-negative estimate",
                });
            }

            distance[next.value()] = next_distance;
            previous[next.value()] = edge;
            frontier.push({.distance = next_distance, .priority = next_distance + *estimate, .node = next});
            peak = std::max(peak, frontier.size());
        }
    }

    return std::unexpected(RoutingError{
        .code = routing_error_code::no_path,
        .message = std::format("no route from node {} to node {}", start.value(), goal.value()),
    });
}

// Dijkstra is A* with a zero heuristic; both share one implementation.
[[nodiscard]] inline std::expected<Route, RoutingError> dijkstra(const graph::Graph& graph, graph::NodeId start,
                                                                 graph::NodeId goal, RouteOptions options = {}) {
    return astar(graph, start, goal, std::move(options), zero_heuristic{});
}

}  // namespace campusroute::routing
