#pragma once

#include "campusroute/model.hpp"

namespace campusroute::graph::policy {

// Small, composable predicates over one connection. They stay free functions so
// they can be passed straight to Graph::outgoing / Graph::neighbors_where, and
// so routing policies can combine them without the graph knowing about costs.

// Graph-building keeps every connection, including ones recorded as closed.
// `is_available` is the default usability rule: unknown availability means the
// school has not announced a closure, so the edge is usable. `is_open` is the
// stricter, explicitly-verified-open rule used by the verified-open scope.
[[nodiscard]] constexpr bool is_available(const Connection& connection) noexcept {
    return connection.availability != Availability::closed;
}

[[nodiscard]] constexpr bool is_open(const Connection& connection) noexcept {
    return connection.availability == Availability::open;
}

[[nodiscard]] constexpr bool is_closed(const Connection& connection) noexcept {
    return connection.availability == Availability::closed;
}

[[nodiscard]] constexpr bool is_availability_known(const Connection& connection) noexcept {
    return connection.availability != Availability::unknown;
}

// Unknown accessibility counts as "not step free": a step-free route may only
// use an edge that was actually verified as step free.
[[nodiscard]] constexpr bool is_step_free(const Connection& connection) noexcept {
    return connection.step_free.value_or(false);
}

[[nodiscard]] constexpr bool is_step_free_unknown(const Connection& connection) noexcept {
    return !connection.step_free.has_value();
}

[[nodiscard]] constexpr bool has_measured_travel_time(const Connection& connection) noexcept {
    return connection.travel_time_s.has_value();
}

[[nodiscard]] constexpr bool has_measured_distance(const Connection& connection) noexcept {
    return connection.distance_m.has_value();
}

[[nodiscard]] constexpr bool is_sheltered(const Connection& connection, double minimum_fraction = 1.0) noexcept {
    return connection.sheltered_fraction.has_value() && *connection.sheltered_fraction >= minimum_fraction;
}

// Stairs and elevators are the connection kinds that always change level.
// A ramp or a passage might or might not, so callers should use
// Graph::crosses_level when the endpoints are known.
[[nodiscard]] constexpr bool is_vertical_transition(const Connection& connection) noexcept {
    switch (connection.kind) {
        case ConnectionKind::stairs:
        case ConnectionKind::elevator:
            return true;
        case ConnectionKind::corridor:
        case ConnectionKind::outdoor_path:
        case ConnectionKind::ramp:
        case ConnectionKind::passage:
            return false;
    }
    return false;
}

}  // namespace campusroute::graph::policy
