#include "campusroute/routing/cost.hpp"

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
    if (!options.allow_restricted_access && !connection.access_requirement.empty() &&
        !(options.allow_cuid_street_entry &&
          connection.access_requirement.starts_with("Columbia ID required for street-side entry."))) {
        return std::nullopt;
    }

    // Unknown availability is open by default; only an explicit school closure
    // removes an edge. Step-free mode still requires verified step-free data.
    if (has_mode(options.mode, TravelMode::step_free) && connection.step_free != true) {
        return std::nullopt;
    }

    // Weather-protected mode is a hard constraint: only fully sheltered edges
    // are eligible. Unknown or partial shelter is not enough.
    if (has_mode(options.mode, TravelMode::weather_protected) &&
        connection.sheltered_fraction.value_or(0.0) < 1.0) {
        return std::nullopt;
    }

    double cost = 0.0;
    if (connection.travel_time_s.has_value()) {
        cost = *connection.travel_time_s;
    } else if (connection.distance_m.has_value()) {
        switch (connection.kind) {
            case ConnectionKind::stairs:
                if (!(options.stair_speed_mps > 0.0)) {
                    return std::nullopt;
                }
                cost = *connection.distance_m / options.stair_speed_mps;
                break;
            case ConnectionKind::elevator:
                if (!(options.elevator_speed_mps > 0.0) || !(options.elevator_wait_s >= 0.0)) {
                    return std::nullopt;
                }
                cost = *connection.distance_m / options.elevator_speed_mps + options.elevator_wait_s;
                break;
            case ConnectionKind::corridor:
            case ConnectionKind::outdoor_path:
            case ConnectionKind::ramp:
            case ConnectionKind::passage:
                if (!(options.walking_speed_mps > 0.0)) {
                    return std::nullopt;
                }
                cost = *connection.distance_m / options.walking_speed_mps;
                break;
        }
    } else {
        return std::nullopt;
    }

    if (!std::isfinite(cost) || cost < 0.0) {
        return std::nullopt;
    }

    return cost;
}

}  // namespace campusroute::routing
