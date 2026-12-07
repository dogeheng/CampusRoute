#pragma once

#include "campusroute/graph/graph.hpp"
#include "campusroute/model.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace campusroute::routing {

enum class routing_error_code : std::uint8_t {
    unknown_node = 0,
    no_path,
    invalid_options,
};

inline constexpr std::size_t routing_error_code_count =
    std::to_underlying(routing_error_code::invalid_options) + 1;

[[nodiscard]] constexpr std::string_view to_string(routing_error_code code) noexcept {
    constexpr std::array<std::string_view, routing_error_code_count> names{
        "unknown_node",
        "no_path",
        "invalid_options",
    };
    const auto index = std::to_underlying(code);
    return index < names.size() ? names[index] : std::string_view{"unknown"};
}

struct RoutingError {
    routing_error_code code{routing_error_code::no_path};
    std::string message;
};

struct SearchStats {
    std::size_t expanded{};
    std::size_t frontier_peak{};
};

// Cost and filtering policy for one query. TravelMode is a bitmask of hard
// constraints; fastest is the zero/default mode. The search always minimizes
// travel time, so combining constraints selects the fastest eligible path.
struct RouteOptions {
    TravelMode mode{TravelMode::fastest};
    double walking_speed_mps{1.4};        // same-level corridor, passage, outdoor path
    double stair_speed_mps{0.5};          // along-stair speed; distance_m is stair length
    double elevator_speed_mps{1.0};       // cabin speed; distance_m is the rise
    double elevator_wait_s{20.0};         // average wait added once per elevator ride
    bool require_open_availability{false};  // unknown availability is allowed by default
    bool allow_restricted_access{false};    // access_requirement must be empty by default
    bool allow_cuid_street_entry{false};
};

struct Route {
    std::vector<graph::NodeId> nodes;
    std::vector<graph::EdgeId> edges;
    double cost{};
    SearchStats stats{};

    [[nodiscard]] std::span<const graph::NodeId> path() const noexcept { return nodes; }
    [[nodiscard]] std::span<const graph::EdgeId> steps() const noexcept { return edges; }
};

[[nodiscard]] std::string format_error(const RoutingError& error);

// Resolves location ids and runs Dijkstra. String-id errors are reported with
// the ids the caller supplied, not with dense node indexes.
[[nodiscard]] std::expected<Route, RoutingError> route_between(
    const graph::Graph& graph, std::string_view from_id, std::string_view to_id,
    RouteOptions options = {});

}  // namespace campusroute::routing
