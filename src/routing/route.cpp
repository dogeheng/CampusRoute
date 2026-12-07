#include "campusroute/routing/route.hpp"

#include "campusroute/routing/search.hpp"

#include <format>
#include <utility>

namespace campusroute::routing {

std::string format_error(const RoutingError& error) {
    return std::format("{}: {}", to_string(error.code), error.message);
}

std::expected<Route, RoutingError> route_between(const graph::Graph& graph, std::string_view from_id,
                                                 std::string_view to_id, RouteOptions options) {
    const auto from = graph.find_location(from_id);
    if (!from.has_value()) {
        return std::unexpected(RoutingError{
            .code = routing_error_code::unknown_node,
            .message = std::format("unknown start location '{}'", from_id),
        });
    }

    const auto to = graph.find_location(to_id);
    if (!to.has_value()) {
        return std::unexpected(RoutingError{
            .code = routing_error_code::unknown_node,
            .message = std::format("unknown destination location '{}'", to_id),
        });
    }

    auto route = dijkstra(graph, *from, *to, std::move(options));
    if (!route.has_value() && route.error().code == routing_error_code::no_path) {
        return std::unexpected(RoutingError{
            .code = routing_error_code::no_path,
            .message = std::format("no route from '{}' to '{}'", from_id, to_id),
        });
    }
    return route;
}

}  // namespace campusroute::routing
