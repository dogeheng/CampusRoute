#include "campusroute/graph/builder.hpp"
#include "campusroute/routing/cost.hpp"
#include "campusroute/routing/route.hpp"
#include "campusroute/routing/search.hpp"
#include "support/test_framework.hpp"

#include <cmath>
#include <cstddef>
#include <format>
#include <initializer_list>
#include <optional>
#include <source_location>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

using campusroute::Availability;
using campusroute::Connection;
using campusroute::ConnectionKind;
using campusroute::Location;
using campusroute::TravelMode;
using campusroute::graph::EdgeId;
using campusroute::graph::Graph;
using campusroute::graph::make_graph;
using campusroute::graph::NodeId;
using campusroute::routing::astar;
using campusroute::routing::dijkstra;
using campusroute::routing::format_error;
using campusroute::routing::Route;
using campusroute::routing::route_between;
using campusroute::routing::RouteOptions;
using campusroute::routing::routing_error_code;
using campusroute::routing::to_string;

[[nodiscard]] constexpr std::size_t operator""_z(unsigned long long value) noexcept {
    return static_cast<std::size_t>(value);
}

struct Network {
    std::vector<Location> locations;
    std::vector<Connection> connections;
};

[[nodiscard]] Location place(std::string id, std::string building, std::string floor_label) {
    Location location;
    location.id = std::move(id);
    location.building = std::move(building);
    location.floor_label = std::move(floor_label);
    return location;
}

[[nodiscard]] Connection edge(std::string id, std::string from, std::string to, ConnectionKind kind,
                              Availability availability, std::optional<bool> step_free,
                              std::optional<double> travel_time = std::nullopt,
                              std::optional<double> distance = std::nullopt,
                              std::optional<double> sheltered = std::nullopt,
                              std::string access = {}) {
    return Connection{
        .id = std::move(id),
        .from_id = std::move(from),
        .to_id = std::move(to),
        .kind = kind,
        .distance_m = distance,
        .travel_time_s = travel_time,
        .step_free = step_free,
        .sheltered_fraction = sheltered,
        .availability = availability,
        .access_requirement = std::move(access),
        .source_id = "routing-test",
    };
}

[[nodiscard]] Graph build(Network network) {
    auto graph = make_graph(std::move(network.locations), std::move(network.connections));
    CHECK(graph.has_value());
    return *std::move(graph);
}

[[nodiscard]] Route expect_route(std::expected<Route, campusroute::routing::RoutingError> result,
                                 std::source_location location = std::source_location::current()) {
    if (!result.has_value()) {
        ::testing::fail(std::format("routing error {}: {}", to_string(result.error().code), result.error().message),
                        location);
    }
    return std::move(*result);
}

[[nodiscard]] NodeId node_of(const Graph& graph, std::string_view id) {
    const auto node = graph.find_location(id);
    CHECK(node.has_value());
    return *node;
}

void expect_edges(const Graph& graph, const Route& route, std::initializer_list<std::string_view> expected) {
    CHECK_EQ(route.edges.size(), expected.size());
    std::size_t index = 0;
    for (const std::string_view id : expected) {
        CHECK(index < route.edges.size());
        CHECK_EQ(std::string_view{graph.connection(route.edges[index]).id}, id);
        ++index;
    }
}

[[nodiscard]] Network main_network() {
    Network network;
    network.locations = {
        place("A:1F", "A", "1F"),
        place("A:2F", "A", "2F"),
        place("B:1F", "B", "1F"),
        place("B:2F", "B", "2F"),
    };
    network.connections = {
        edge("a1-a2-stairs", "A:1F", "A:2F", ConnectionKind::stairs, Availability::open, false, 60.0),
        edge("a2-a1-stairs", "A:2F", "A:1F", ConnectionKind::stairs, Availability::open, false, 60.0),
        edge("a1-a2-elevator", "A:1F", "A:2F", ConnectionKind::elevator, Availability::open, true, 90.0),
        edge("a2-a1-elevator", "A:2F", "A:1F", ConnectionKind::elevator, Availability::open, true, 90.0),
        edge("a2-b2-bridge", "A:2F", "B:2F", ConnectionKind::passage, Availability::open, true, 40.0,
             std::nullopt, 1.0),
        edge("b2-a2-bridge", "B:2F", "A:2F", ConnectionKind::passage, Availability::open, true, 40.0,
             std::nullopt, 1.0),
        edge("b2-b1-stairs", "B:2F", "B:1F", ConnectionKind::stairs, Availability::open, false, 20.0),
        edge("b1-b2-stairs", "B:1F", "B:2F", ConnectionKind::stairs, Availability::open, false, 20.0),
        edge("a1-b1-outdoor", "A:1F", "B:1F", ConnectionKind::outdoor_path, Availability::open, true, 200.0,
             std::nullopt, 0.0),
        edge("b1-a1-outdoor", "B:1F", "A:1F", ConnectionKind::outdoor_path, Availability::open, true, 200.0,
             std::nullopt, 0.0),
        edge("a1-b1-tunnel", "A:1F", "B:1F", ConnectionKind::passage, Availability::open, true, 260.0,
             std::nullopt, 1.0),
        edge("b1-a1-tunnel", "B:1F", "A:1F", ConnectionKind::passage, Availability::open, true, 260.0,
             std::nullopt, 1.0),
    };
    return network;
}

[[nodiscard]] Network simple_network(Connection connection) {
    Network network;
    network.locations = {place("A:1F", "A", "1F"), place("B:1F", "B", "1F")};
    network.connections = {std::move(connection)};
    return network;
}

}  // namespace

TEST(dijkstra_finds_lowest_cost_path) {
    const Graph graph = build(main_network());
    const Route route = expect_route(dijkstra(graph, node_of(graph, "A:1F"), node_of(graph, "B:1F")));

    CHECK(std::abs(route.cost - 120.0) < 1e-9);
    CHECK_EQ(route.nodes.size(), 4_z);
    CHECK_EQ(route.edges.size(), 3_z);
    expect_edges(graph, route, {"a1-a2-stairs", "a2-b2-bridge", "b2-b1-stairs"});
    CHECK(route.stats.expanded > 0);
    CHECK(route.stats.frontier_peak > 0);
}

TEST(dijkstra_respects_direction) {
    Network network;
    network.locations = {place("A:1F", "A", "1F"), place("B:1F", "B", "1F")};
    network.connections = {
        edge("a-b", "A:1F", "B:1F", ConnectionKind::corridor, Availability::open, true, 10.0),
    };
    const Graph graph = build(std::move(network));

    const Route forward = expect_route(dijkstra(graph, node_of(graph, "A:1F"), node_of(graph, "B:1F")));
    CHECK(std::abs(forward.cost - 10.0) < 1e-9);

    const auto backward = dijkstra(graph, node_of(graph, "B:1F"), node_of(graph, "A:1F"));
    CHECK(!backward.has_value());
    CHECK(backward.error().code == routing_error_code::no_path);
}

TEST(same_location_is_a_zero_cost_route) {
    const Graph graph = build(main_network());
    const NodeId a1 = node_of(graph, "A:1F");
    const Route route = expect_route(dijkstra(graph, a1, a1));

    CHECK_EQ(route.cost, 0.0);
    CHECK_EQ(route.nodes.size(), 1_z);
    CHECK_EQ(route.edges.size(), 0_z);
    CHECK_EQ(route.stats.expanded, 0_z);
}

TEST(unknown_node_is_reported) {
    const Graph graph = build(main_network());
    const auto result = dijkstra(graph, NodeId{99}, node_of(graph, "A:1F"));
    CHECK(!result.has_value());
    CHECK(result.error().code == routing_error_code::unknown_node);
    CHECK(!result.error().message.empty());
}

TEST(closed_edges_are_never_used) {
    Network network;
    network.locations = {
        place("A:1F", "A", "1F"),
        place("B:1F", "B", "1F"),
        place("C:1F", "C", "1F"),
    };
    network.connections = {
        edge("a-b-closed", "A:1F", "B:1F", ConnectionKind::corridor, Availability::closed, true, 1.0),
        edge("a-c", "A:1F", "C:1F", ConnectionKind::corridor, Availability::open, true, 5.0),
        edge("c-b", "C:1F", "B:1F", ConnectionKind::corridor, Availability::open, true, 5.0),
    };
    const Graph graph = build(std::move(network));

    const Route route = expect_route(dijkstra(graph, node_of(graph, "A:1F"), node_of(graph, "B:1F")));
    CHECK(std::abs(route.cost - 10.0) < 1e-9);
    expect_edges(graph, route, {"a-c", "c-b"});

    const Route step_free = expect_route(
        dijkstra(graph, node_of(graph, "A:1F"), node_of(graph, "B:1F"), {.mode = TravelMode::step_free}));
    CHECK(std::abs(step_free.cost - 10.0) < 1e-9);
    expect_edges(graph, step_free, {"a-c", "c-b"});
}

TEST(step_free_mode_skips_stairs) {
    const Graph graph = build(main_network());
    const NodeId a1 = node_of(graph, "A:1F");
    const NodeId b2 = node_of(graph, "B:2F");

    const Route fastest = expect_route(dijkstra(graph, a1, b2));
    CHECK(std::abs(fastest.cost - 100.0) < 1e-9);
    expect_edges(graph, fastest, {"a1-a2-stairs", "a2-b2-bridge"});

    const Route step_free = expect_route(dijkstra(graph, a1, b2, {.mode = TravelMode::step_free}));
    CHECK(std::abs(step_free.cost - 130.0) < 1e-9);
    expect_edges(graph, step_free, {"a1-a2-elevator", "a2-b2-bridge"});
}

TEST(step_free_mode_rejects_unknown_accessibility) {
    const Graph graph =
        build(simple_network(edge("unknown", "A:1F", "B:1F", ConnectionKind::passage, Availability::open,
                                  std::nullopt, 5.0)));

    const Route fastest = expect_route(dijkstra(graph, node_of(graph, "A:1F"), node_of(graph, "B:1F")));
    CHECK(std::abs(fastest.cost - 5.0) < 1e-9);

    const auto step_free =
        dijkstra(graph, node_of(graph, "A:1F"), node_of(graph, "B:1F"), {.mode = TravelMode::step_free});
    CHECK(!step_free.has_value());
    CHECK(step_free.error().code == routing_error_code::no_path);
}

TEST(restricted_access_is_opt_in) {
    const Graph graph = build(simple_network(edge("staff", "A:1F", "B:1F", ConnectionKind::elevator,
                                                  Availability::open, true, 10.0, std::nullopt, 1.0, "staff only")));

    const auto denied =
        dijkstra(graph, node_of(graph, "A:1F"), node_of(graph, "B:1F"), {.mode = TravelMode::step_free});
    CHECK(!denied.has_value());
    CHECK(denied.error().code == routing_error_code::no_path);

    const Route allowed = expect_route(dijkstra(
        graph, node_of(graph, "A:1F"), node_of(graph, "B:1F"),
        {.mode = TravelMode::step_free, .allow_restricted_access = true}));
    CHECK(std::abs(allowed.cost - 10.0) < 1e-9);
}

TEST(unknown_availability_is_allowed_by_default) {
    const Graph graph =
        build(simple_network(edge("candidate", "A:1F", "B:1F", ConnectionKind::passage, Availability::unknown,
                                  true, 10.0)));

    const Route candidate = expect_route(dijkstra(graph, node_of(graph, "A:1F"), node_of(graph, "B:1F")));
    CHECK(std::abs(candidate.cost - 10.0) < 1e-9);

    const auto strict =
        dijkstra(graph, node_of(graph, "A:1F"), node_of(graph, "B:1F"), {.require_open_availability = true});
    CHECK(!strict.has_value());
    CHECK(strict.error().code == routing_error_code::no_path);

    const Route step_free =
        expect_route(dijkstra(graph, node_of(graph, "A:1F"), node_of(graph, "B:1F"), {.mode = TravelMode::step_free}));
    CHECK(std::abs(step_free.cost - 10.0) < 1e-9);

    const auto strict_step_free = dijkstra(graph, node_of(graph, "A:1F"), node_of(graph, "B:1F"),
                                           {.mode = TravelMode::step_free, .require_open_availability = true});
    CHECK(!strict_step_free.has_value());
    CHECK(strict_step_free.error().code == routing_error_code::no_path);
}

TEST(weather_mode_uses_only_sheltered_edges) {
    Network network;
    network.locations = {place("A:1F", "A", "1F"), place("B:1F", "B", "1F")};
    network.connections = {
        edge("outdoor", "A:1F", "B:1F", ConnectionKind::outdoor_path, Availability::open, true, 100.0,
             std::nullopt, 0.0),
        edge("tunnel", "A:1F", "B:1F", ConnectionKind::passage, Availability::open, true, 150.0, std::nullopt, 1.0),
    };
    const Graph graph = build(std::move(network));

    const Route fastest = expect_route(dijkstra(graph, node_of(graph, "A:1F"), node_of(graph, "B:1F")));
    CHECK(std::abs(fastest.cost - 100.0) < 1e-9);
    expect_edges(graph, fastest, {"outdoor"});

    const Route weather = expect_route(dijkstra(graph, node_of(graph, "A:1F"), node_of(graph, "B:1F"),
                                                {.mode = TravelMode::weather_protected}));
    CHECK(std::abs(weather.cost - 150.0) < 1e-9);
    expect_edges(graph, weather, {"tunnel"});
}

TEST(astar_matches_dijkstra_with_zero_heuristic) {
    const Graph graph = build(main_network());
    const NodeId a1 = node_of(graph, "A:1F");
    const NodeId b1 = node_of(graph, "B:1F");

    const Route dijkstra_route = expect_route(dijkstra(graph, a1, b1));
    const Route astar_route = expect_route(astar(graph, a1, b1));

    CHECK(std::abs(dijkstra_route.cost - astar_route.cost) < 1e-9);
    CHECK_EQ(astar_route.nodes.size(), dijkstra_route.nodes.size());
    for (std::size_t index = 0; index < astar_route.nodes.size(); ++index) {
        CHECK_EQ(astar_route.nodes[index].value(), dijkstra_route.nodes[index].value());
    }
}

TEST(astar_accepts_a_custom_heuristic) {
    const Graph graph = build(main_network());
    const auto heuristic = [](NodeId node, NodeId goal) { return node == goal ? 0.0 : 1.0; };
    const Route route = expect_route(
        astar(graph, node_of(graph, "A:1F"), node_of(graph, "B:1F"), {}, heuristic));
    CHECK(std::abs(route.cost - 120.0) < 1e-9);
}

TEST(invalid_options_are_reported) {
    const Graph graph = build(main_network());
    const NodeId a1 = node_of(graph, "A:1F");
    const NodeId b1 = node_of(graph, "B:1F");

    const auto zero_speed = dijkstra(graph, a1, b1, {.walking_speed_mps = 0.0});
    CHECK(!zero_speed.has_value());
    CHECK(zero_speed.error().code == routing_error_code::invalid_options);

    const auto zero_stair_speed = dijkstra(graph, a1, b1, {.stair_speed_mps = 0.0});
    CHECK(!zero_stair_speed.has_value());
    CHECK(zero_stair_speed.error().code == routing_error_code::invalid_options);

    const auto zero_elevator_speed = dijkstra(graph, a1, b1, {.elevator_speed_mps = 0.0});
    CHECK(!zero_elevator_speed.has_value());
    CHECK(zero_elevator_speed.error().code == routing_error_code::invalid_options);

    const auto negative_wait = dijkstra(graph, a1, b1, {.elevator_wait_s = -1.0});
    CHECK(!negative_wait.has_value());
    CHECK(negative_wait.error().code == routing_error_code::invalid_options);

    const auto negative_heuristic = astar(graph, a1, b1, {}, [](NodeId, NodeId) { return -1.0; });
    CHECK(!negative_heuristic.has_value());
    CHECK(negative_heuristic.error().code == routing_error_code::invalid_options);
}

TEST(distance_is_used_when_time_is_missing) {
    const Graph graph = build(simple_network(edge("distance", "A:1F", "B:1F", ConnectionKind::corridor,
                                                  Availability::open, true, std::nullopt, 140.0)));
    const Route route = expect_route(dijkstra(graph, node_of(graph, "A:1F"), node_of(graph, "B:1F")));
    CHECK(std::abs(route.cost - 100.0) < 1e-9);

    const Graph no_cost = build(simple_network(edge("no-cost", "A:1F", "B:1F", ConnectionKind::corridor,
                                                    Availability::open, true, std::nullopt, std::nullopt)));
    const auto blocked = dijkstra(no_cost, node_of(no_cost, "A:1F"), node_of(no_cost, "B:1F"));
    CHECK(!blocked.has_value());
    CHECK(blocked.error().code == routing_error_code::no_path);
}

TEST(stairs_and_elevator_use_kind_specific_speeds) {
    const Graph stairs = build(simple_network(edge(
        "stairs", "A:1F", "B:1F", ConnectionKind::stairs, Availability::open, false, std::nullopt, 10.0)));
    const Route stairs_route = expect_route(dijkstra(stairs, node_of(stairs, "A:1F"), node_of(stairs, "B:1F")));
    CHECK(std::abs(stairs_route.cost - 20.0) < 1e-9);  // 10 m / 0.5 m/s

    const Graph elevator = build(simple_network(edge(
        "elevator", "A:1F", "B:1F", ConnectionKind::elevator, Availability::open, true, std::nullopt, 13.0)));
    const Route elevator_route =
        expect_route(dijkstra(elevator, node_of(elevator, "A:1F"), node_of(elevator, "B:1F")));
    CHECK(std::abs(elevator_route.cost - 33.0) < 1e-9);  // 13 m / 1.0 m/s + 20 s wait

    // An explicit measured time wins over any distance-based estimate.
    const Graph measured = build(simple_network(edge(
        "measured-stairs", "A:1F", "B:1F", ConnectionKind::stairs, Availability::open, false, 4.0, 10.0)));
    const Route measured_route =
        expect_route(dijkstra(measured, node_of(measured, "A:1F"), node_of(measured, "B:1F")));
    CHECK(std::abs(measured_route.cost - 4.0) < 1e-9);
}

TEST(kind_speeds_and_elevator_wait_are_configurable) {
    const Graph stairs = build(simple_network(edge(
        "stairs", "A:1F", "B:1F", ConnectionKind::stairs, Availability::open, false, std::nullopt, 10.0)));
    const Route stairs_route = expect_route(dijkstra(
        stairs, node_of(stairs, "A:1F"), node_of(stairs, "B:1F"), {.stair_speed_mps = 0.4}));
    CHECK(std::abs(stairs_route.cost - 25.0) < 1e-9);

    const Graph elevator = build(simple_network(edge(
        "elevator", "A:1F", "B:1F", ConnectionKind::elevator, Availability::open, true, std::nullopt, 13.0)));
    const Route elevator_route = expect_route(dijkstra(
        elevator, node_of(elevator, "A:1F"), node_of(elevator, "B:1F"),
        {.elevator_speed_mps = 2.0, .elevator_wait_s = 5.0}));
    CHECK(std::abs(elevator_route.cost - 11.5) < 1e-9);  // 13 / 2 + 5
}

TEST(step_free_distance_only_route_uses_elevator) {
    Network network;
    network.locations = {place("A:1F", "A", "1F"), place("B:1F", "B", "1F")};
    network.connections = {
        edge("stairs", "A:1F", "B:1F", ConnectionKind::stairs, Availability::open, false, std::nullopt, 5.0),
        edge("elevator", "A:1F", "B:1F", ConnectionKind::elevator, Availability::open, true, std::nullopt, 13.0),
    };
    const Graph graph = build(std::move(network));

    const Route fastest = expect_route(dijkstra(graph, node_of(graph, "A:1F"), node_of(graph, "B:1F")));
    CHECK(std::abs(fastest.cost - 10.0) < 1e-9);  // 5 m / 0.5 m/s
    expect_edges(graph, fastest, {"stairs"});

    const Route step_free = expect_route(
        dijkstra(graph, node_of(graph, "A:1F"), node_of(graph, "B:1F"), {.mode = TravelMode::step_free}));
    CHECK(std::abs(step_free.cost - 33.0) < 1e-9);  // 13 m / 1.0 m/s + 20 s
    expect_edges(graph, step_free, {"elevator"});
}

TEST(weather_mode_treats_unknown_shelter_as_unsheltered) {
    Network network;
    network.locations = {place("A:1F", "A", "1F"), place("B:1F", "B", "1F")};
    network.connections = {
        edge("unknown-shelter", "A:1F", "B:1F", ConnectionKind::corridor, Availability::open, true, 100.0),
        edge("sheltered", "A:1F", "B:1F", ConnectionKind::passage, Availability::open, true, 120.0,
             std::nullopt, 1.0),
    };
    const Graph graph = build(std::move(network));

    const Route fastest = expect_route(dijkstra(graph, node_of(graph, "A:1F"), node_of(graph, "B:1F")));
    CHECK(std::abs(fastest.cost - 100.0) < 1e-9);
    expect_edges(graph, fastest, {"unknown-shelter"});

    const Route weather = expect_route(dijkstra(graph, node_of(graph, "A:1F"), node_of(graph, "B:1F"),
                                                {.mode = TravelMode::weather_protected}));
    CHECK(std::abs(weather.cost - 120.0) < 1e-9);
    expect_edges(graph, weather, {"sheltered"});
}

TEST(weather_mode_rejects_unsheltered_and_partial_shelter) {
    const Graph unsheltered = build(simple_network(edge(
        "outdoor", "A:1F", "B:1F", ConnectionKind::outdoor_path, Availability::open, true, 100.0, std::nullopt, 0.0)));
    CHECK(expect_route(dijkstra(unsheltered, node_of(unsheltered, "A:1F"), node_of(unsheltered, "B:1F")))
              .cost == 100.0);
    const auto no_shelter = dijkstra(unsheltered, node_of(unsheltered, "A:1F"), node_of(unsheltered, "B:1F"),
                                     {.mode = TravelMode::weather_protected});
    CHECK(!no_shelter.has_value());
    CHECK(no_shelter.error().code == routing_error_code::no_path);

    const Graph partial = build(simple_network(edge(
        "canopy", "A:1F", "B:1F", ConnectionKind::corridor, Availability::open, true, 100.0, std::nullopt, 0.5)));
    CHECK(expect_route(dijkstra(partial, node_of(partial, "A:1F"), node_of(partial, "B:1F"))).cost == 100.0);
    const auto partial_shelter = dijkstra(partial, node_of(partial, "A:1F"), node_of(partial, "B:1F"),
                                          {.mode = TravelMode::weather_protected});
    CHECK(!partial_shelter.has_value());
    CHECK(partial_shelter.error().code == routing_error_code::no_path);
}

TEST(combined_step_free_and_weather_constraints) {
    Network network;
    network.locations = {place("A:1F", "A", "1F"), place("B:1F", "B", "1F")};
    network.connections = {
        edge("stairs-sheltered", "A:1F", "B:1F", ConnectionKind::stairs, Availability::open, false, 10.0,
             std::nullopt, 1.0),
        edge("ramp-unsheltered", "A:1F", "B:1F", ConnectionKind::ramp, Availability::open, true, 10.0,
             std::nullopt, 0.0),
        edge("both", "A:1F", "B:1F", ConnectionKind::passage, Availability::open, true, 20.0, std::nullopt, 1.0),
    };
    const Graph graph = build(std::move(network));

    const Route weather = expect_route(dijkstra(graph, node_of(graph, "A:1F"), node_of(graph, "B:1F"),
                                                {.mode = TravelMode::weather_protected}));
    CHECK(std::abs(weather.cost - 10.0) < 1e-9);
    expect_edges(graph, weather, {"stairs-sheltered"});

    const Route step_free = expect_route(dijkstra(graph, node_of(graph, "A:1F"), node_of(graph, "B:1F"),
                                                 {.mode = TravelMode::step_free}));
    CHECK(std::abs(step_free.cost - 10.0) < 1e-9);
    expect_edges(graph, step_free, {"ramp-unsheltered"});

    // Both hard constraints must hold; only "both" qualifies, even though it is
    // slower than either single-constraint option.
    const Route combined = expect_route(
        dijkstra(graph, node_of(graph, "A:1F"), node_of(graph, "B:1F"),
                 {.mode = TravelMode::step_free | TravelMode::weather_protected}));
    CHECK(std::abs(combined.cost - 20.0) < 1e-9);
    expect_edges(graph, combined, {"both"});
}

TEST(combined_modes_return_no_path_when_no_edge_satisfies_all_constraints) {
    Network network;
    network.locations = {place("A:1F", "A", "1F"), place("B:1F", "B", "1F")};
    network.connections = {
        edge("stairs-sheltered", "A:1F", "B:1F", ConnectionKind::stairs, Availability::open, false, 10.0,
             std::nullopt, 1.0),
        edge("ramp-unsheltered", "A:1F", "B:1F", ConnectionKind::ramp, Availability::open, true, 10.0,
             std::nullopt, 0.0),
    };
    const Graph graph = build(std::move(network));

    const auto combined = dijkstra(graph, node_of(graph, "A:1F"), node_of(graph, "B:1F"),
                                   {.mode = TravelMode::step_free | TravelMode::weather_protected});
    CHECK(!combined.has_value());
    CHECK(combined.error().code == routing_error_code::no_path);
}

TEST(combined_modes_reject_unknown_step_free_even_when_sheltered) {
    const Graph graph = build(simple_network(edge("bridge", "A:1F", "B:1F", ConnectionKind::passage,
                                                  Availability::open, std::nullopt, 10.0, std::nullopt, 1.0)));

    const Route weather = expect_route(dijkstra(graph, node_of(graph, "A:1F"), node_of(graph, "B:1F"),
                                                {.mode = TravelMode::weather_protected}));
    CHECK(std::abs(weather.cost - 10.0) < 1e-9);
    expect_edges(graph, weather, {"bridge"});

    const auto combined = dijkstra(graph, node_of(graph, "A:1F"), node_of(graph, "B:1F"),
                                   {.mode = TravelMode::step_free | TravelMode::weather_protected});
    CHECK(!combined.has_value());
    CHECK(combined.error().code == routing_error_code::no_path);
}

TEST(route_between_resolves_location_ids) {
    const Graph graph = build(main_network());
    const Route route = expect_route(route_between(graph, "A:1F", "B:1F"));
    CHECK(std::abs(route.cost - 120.0) < 1e-9);

    const auto missing = route_between(graph, "A:1F", "Z:9F");
    CHECK(!missing.has_value());
    CHECK(missing.error().code == routing_error_code::unknown_node);
    CHECK(missing.error().message.find("Z:9F") != std::string::npos);
    CHECK(format_error(missing.error()).find("unknown_node") != std::string::npos);
}

TEST(route_exposes_spans_and_vertical_edges) {
    const Graph graph = build(main_network());
    const Route route = expect_route(route_between(graph, "A:1F", "B:1F"));

    CHECK_EQ(route.path().size(), 4_z);
    CHECK_EQ(route.steps().size(), 3_z);

    std::size_t vertical = 0;
    for (const EdgeId edge : route.steps()) {
        if (graph.crosses_level(edge)) {
            ++vertical;
        }
    }
    CHECK_EQ(vertical, 3_z);
    CHECK_EQ(std::string_view{graph.location(route.path().front()).id}, "A:1F");
    CHECK_EQ(std::string_view{graph.location(route.path().back()).id}, "B:1F");
}
