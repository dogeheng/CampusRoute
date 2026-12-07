#include "campusroute/routing/cost.hpp"

#include <algorithm>
#include <cmath>
#include <optional>

namespace campusroute::routing {

std::optional<double> edge_cost(const graph::Graph& graph, graph::EdgeId edge, const RouteOptions& options) {
    const Connection& connection = graph.connection(edge);

    // A closed connection is never usable. Unknown availability is usable only
    // when the caller explicitly accepts candidate data.
    if (connection.availability == Availability::closed) {
        return std::nullopt;
    }
    if (options.require_open_availability && connection.availability != Availability::open) {
        return std::nullopt;
    }
    if (!options.allow_restricted_access && !connection.access_requirement.empty()) {
        return std::nullopt;
    }

    // Step-free mode is strict: verified true and an open connection. Unknown
    // accessibility is never silently treated as accessible.
    if (options.mode == TravelMode::step_free &&
        (connection.step_free != true || connection.availability != Availability::open)) {
        return std::nullopt;
    }

    double cost = 0.0;
    if (connection.travel_time_s.has_value()) {
        cost = *connection.travel_time_s;
    } else if (connection.distance_m.has_value() && options.walking_speed_mps > 0.0) {
        cost = *connection.distance_m / options.walking_speed_mps;
    } else {
        return std::nullopt;
    }

    if (!std::isfinite(cost) || cost < 0.0) {
        return std::nullopt;
    }

    if (options.mode == TravelMode::weather_protected) {
        const double shelter = std::clamp(connection.sheltered_fraction.value_or(0.0), 0.0, 1.0);
        cost *= 1.0 + options.unsheltered_penalty * (1.0 - shelter);
    }
    return cost;
}

}  // namespace campusroute::routing
