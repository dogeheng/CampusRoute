#include "campusroute/graph/builder.hpp"
#include "campusroute/graph/policy.hpp"
#include "support/test_framework.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

using campusroute::Availability;
using campusroute::Connection;
using campusroute::ConnectionKind;
using campusroute::Location;
using campusroute::graph::EdgeId;
using campusroute::graph::format_report;
using campusroute::graph::Graph;
using campusroute::graph::GraphBuilder;
using campusroute::graph::GraphStats;
using campusroute::graph::Issue;
using campusroute::graph::IssueCode;
using campusroute::graph::make_graph;
using campusroute::graph::NodeId;
using campusroute::graph::Severity;
using campusroute::graph::validate_records;
using campusroute::graph::ValidationReport;
namespace policy = campusroute::graph::policy;

[[nodiscard]] constexpr std::size_t operator""_z(unsigned long long value) noexcept {
    return static_cast<std::size_t>(value);
}

[[nodiscard]] Location make_location(std::string id, std::string building, std::string floor_label) {
    Location location;
    location.id = std::move(id);
    location.building = std::move(building);
    location.floor_label = std::move(floor_label);
    return location;
}

[[nodiscard]] Connection make_edge(std::string id, std::string from, std::string to, ConnectionKind kind,
                                   Availability availability, std::optional<bool> step_free,
                                   std::optional<double> travel_time_s = std::nullopt,
                                   std::optional<double> distance_m = std::nullopt) {
    return Connection{
        .id = std::move(id),
        .from_id = std::move(from),
        .to_id = std::move(to),
        .kind = kind,
        .distance_m = distance_m,
        .travel_time_s = travel_time_s,
        .step_free = step_free,
        .sheltered_fraction = std::nullopt,
        .availability = availability,
        .access_requirement = {},
        .source_id = "test-source",
    };
}

struct Network {
    std::vector<Location> locations;
    std::vector<Connection> connections;
};

// A small campus: two buildings connected by stairs and an elevator, a
// skybridge, an outdoor gate with unknown metadata, and one same-level
// corridor. Every directed connection has its reverse, so the fixture itself
// has no warnings.
[[nodiscard]] Network sample_network() {
    Network network;
    network.locations = {
        make_location("CEPSR:1F", "CEPSR", "1F"),
        make_location("CEPSR:2F", "CEPSR", "2F"),
        make_location("CEPSR:2F-lobby", "CEPSR", "2F"),
        make_location("CEPSR:9F", "CEPSR", "9F"),
        make_location("Mudd:10F", "Mudd", "10F"),
        make_location("Mudd:11F", "Mudd", "11F"),
        make_location("NW:1F", "NW", "1F"),
        make_location("Pupin:2F", "Pupin", "2F"),
        make_location("outdoors:gate", "Outdoors", "G"),
    };

    network.connections = {
        make_edge("nw-1f-to-pupin-2f", "NW:1F", "Pupin:2F", ConnectionKind::passage, Availability::open, true, 150.0,
                  120.0),
        make_edge("pupin-2f-to-nw-1f", "Pupin:2F", "NW:1F", ConnectionKind::passage, Availability::open, true, 150.0,
                  120.0),
        make_edge("cepsr-1f-to-2f", "CEPSR:1F", "CEPSR:2F", ConnectionKind::stairs, Availability::open, false, 40.0),
        make_edge("cepsr-2f-to-1f", "CEPSR:2F", "CEPSR:1F", ConnectionKind::stairs, Availability::open, false, 40.0),
        make_edge("cepsr-9f-to-mudd-10f", "CEPSR:9F", "Mudd:10F", ConnectionKind::passage, Availability::open, true,
                  60.0),
        make_edge("mudd-10f-to-cepsr-9f", "Mudd:10F", "CEPSR:9F", ConnectionKind::passage, Availability::open, true,
                  60.0),
        make_edge("mudd-10f-to-11f-elevator", "Mudd:10F", "Mudd:11F", ConnectionKind::elevator, Availability::open,
                  true, 25.0),
        make_edge("mudd-11f-to-10f-elevator", "Mudd:11F", "Mudd:10F", ConnectionKind::elevator, Availability::closed,
                  true, 25.0),
        make_edge("cepsr-2f-to-gate", "CEPSR:2F", "outdoors:gate", ConnectionKind::passage, Availability::unknown,
                  std::nullopt),
        make_edge("gate-to-cepsr-2f", "outdoors:gate", "CEPSR:2F", ConnectionKind::passage, Availability::unknown,
                  std::nullopt),
        make_edge("cepsr-2f-to-lobby", "CEPSR:2F", "CEPSR:2F-lobby", ConnectionKind::corridor, Availability::open, true,
                  20.0),
        make_edge("cepsr-lobby-to-2f", "CEPSR:2F-lobby", "CEPSR:2F", ConnectionKind::corridor, Availability::open, true,
                  20.0),
    };
    return network;
}

[[nodiscard]] Graph build_sample_graph() {
    const Network network = sample_network();
    auto built = make_graph(network.locations, network.connections);
    CHECK(built.has_value());
    return *std::move(built);
}

[[nodiscard]] NodeId node_of(const Graph& graph, std::string_view location_id) {
    const auto node = graph.find_location(location_id);
    CHECK(node.has_value());
    return *node;
}

[[nodiscard]] EdgeId edge_of(const Graph& graph, std::string_view connection_id) {
    const auto edge = graph.find_connection(connection_id);
    CHECK(edge.has_value());
    return *edge;
}

[[nodiscard]] bool has_issue(const ValidationReport& report, IssueCode code) {
    return std::ranges::any_of(report.issues(), [code](const Issue& issue) { return issue.code == code; });
}

[[nodiscard]] std::size_t count_issues(const ValidationReport& report, IssueCode code) {
    return static_cast<std::size_t>(std::ranges::count_if(report.issues(), [code](const Issue& issue) {
        return issue.code == code;
    }));
}

template <std::ranges::input_range Range>
[[nodiscard]] bool contains_node(const Graph& graph, Range&& nodes, std::string_view location_id) {
    return std::ranges::any_of(nodes, [&](NodeId node) {
        return std::string_view{graph.location(node).id} == location_id;
    });
}

}  // namespace

TEST(empty_records_build_an_empty_graph) {
    GraphBuilder builder;
    auto built = builder.build();
    CHECK(built.has_value());
    CHECK(built->empty());
    CHECK_EQ(built->location_count(), 0_z);
    CHECK_EQ(built->connection_count(), 0_z);
    CHECK(std::ranges::empty(built->nodes()));
    CHECK(std::ranges::empty(built->edges()));
    CHECK(!built->find_location("CEPSR:1F").has_value());
    CHECK(!built->find_connection("anything").has_value());
    CHECK_EQ(built->floor("CEPSR", "1F"), nullptr);
    CHECK_EQ(built->out_degree(NodeId{}), 0_z);

    const GraphStats stats = built->stats();
    CHECK_EQ(stats.locations, 0_z);
    CHECK_EQ(stats.connections, 0_z);
    CHECK_EQ(stats.timed_fraction(), 0.0);
}

TEST(indexes_locations_and_connections) {
    const Graph graph = build_sample_graph();

    CHECK_EQ(graph.location_count(), 9_z);
    CHECK_EQ(graph.connection_count(), 12_z);
    CHECK_EQ(graph.buildings().size(), 5_z);
    CHECK_EQ(graph.floors().size(), 8_z);

    const auto cepsr9 = graph.find_location("CEPSR:9F");
    CHECK(cepsr9.has_value());
    CHECK_EQ(std::string_view{graph.location(*cepsr9).building}, "CEPSR");
    CHECK_EQ(std::string_view{graph.location(*cepsr9).floor_label}, "9F");
    CHECK_EQ(std::string_view{graph.location(*cepsr9).id}, "CEPSR:9F");
    CHECK(!graph.find_location("CEPSR:42F").has_value());

    const auto skybridge = graph.find_connection("cepsr-9f-to-mudd-10f");
    CHECK(skybridge.has_value());
    CHECK_EQ(graph.source(*skybridge).value(), node_of(graph, "CEPSR:9F").value());
    CHECK_EQ(graph.target(*skybridge).value(), node_of(graph, "Mudd:10F").value());
    CHECK(!graph.find_connection("missing-edge").has_value());

    CHECK(std::ranges::any_of(graph.buildings(), [](std::string_view building) { return building == "CEPSR"; }));
}

TEST(adjacency_respects_direction) {
    const Graph graph = build_sample_graph();
    const NodeId nw = node_of(graph, "NW:1F");
    const NodeId pupin = node_of(graph, "Pupin:2F");

    CHECK_EQ(graph.out_degree(nw), 1_z);
    CHECK_EQ(graph.in_degree(nw), 1_z);
    CHECK(contains_node(graph, graph.neighbors(nw), "Pupin:2F"));
    CHECK(!contains_node(graph, graph.neighbors(nw), "CEPSR:2F"));
    CHECK(contains_node(graph, graph.predecessors(pupin), "NW:1F"));

    const auto outgoing = graph.out_edges(nw);
    CHECK_EQ(outgoing.size(), 1_z);
    CHECK_EQ(std::string_view{graph.connection(outgoing.front()).id}, "nw-1f-to-pupin-2f");

    // The lobby corridor exists in both directions; it is the only same-level
    // pair in the fixture.
    const NodeId lobby = node_of(graph, "CEPSR:2F-lobby");
    CHECK_EQ(graph.out_degree(lobby), 1_z);
    CHECK_EQ(graph.in_degree(lobby), 1_z);
}

TEST(groups_locations_by_building_and_floor_label) {
    const Graph graph = build_sample_graph();

    CHECK_EQ(graph.nodes_on_floor("CEPSR", "2F").size(), 2_z);
    CHECK(contains_node(graph, graph.nodes_on_floor("CEPSR", "2F"), "CEPSR:2F-lobby"));
    CHECK_EQ(graph.nodes_on_floor("CEPSR", "7F").size(), 0_z);
    CHECK_EQ(graph.floor("CEPSR", "7F"), nullptr);

    const auto* mudd10 = graph.floor("Mudd", "10F");
    CHECK(mudd10 != nullptr);
    CHECK_EQ(mudd10->size(), 1_z);
    CHECK_EQ(std::string_view{mudd10->building}, "Mudd");
    CHECK_EQ(std::string_view{mudd10->floor_label}, "10F");

    CHECK_EQ(graph.nodes_in_building("CEPSR").size(), 4_z);
    CHECK_EQ(graph.nodes_in_building("Pupin").size(), 1_z);
    CHECK_EQ(graph.nodes_in_building("Nowhere").size(), 0_z);

    CHECK(graph.crosses_level(edge_of(graph, "cepsr-1f-to-2f")));
    CHECK(!graph.crosses_level(edge_of(graph, "cepsr-2f-to-lobby")));
    CHECK_EQ(static_cast<std::size_t>(std::ranges::distance(graph.vertical_edges())), 10_z);
}

TEST(validation_rejects_duplicate_ids) {
    GraphBuilder builder;
    builder.add_location(make_location("A:1F", "A", "1F"));
    builder.add_location(make_location("A:2F", "A", "2F"));
    builder.add_location(make_location("A:1F", "A", "1F"));
    builder.add_connection(make_edge("e1", "A:1F", "A:2F", ConnectionKind::corridor, Availability::open, true));
    builder.add_connection(make_edge("e1", "A:1F", "A:2F", ConnectionKind::corridor, Availability::open, true));

    const ValidationReport report = builder.validate();
    CHECK(report.has_errors());
    CHECK(has_issue(report, IssueCode::duplicate_location));
    CHECK(has_issue(report, IssueCode::duplicate_connection));
    CHECK_EQ(report.count(Severity::error), 2_z);

    const auto duplicates = std::ranges::find_if(report.issues(), [](const Issue& issue) {
        return issue.code == IssueCode::duplicate_connection;
    });
    CHECK(duplicates != report.issues().end());
    CHECK_EQ(std::string_view{duplicates->subject}, "e1");

    const auto built = builder.build();
    CHECK(!built.has_value());
    CHECK_EQ(built.error().count(Severity::error), 2_z);
    CHECK(format_report(built.error()).find("duplicate_connection") != std::string::npos);
}

TEST(validation_rejects_dangling_endpoints) {
    GraphBuilder builder;
    builder.add_location(make_location("A:1F", "A", "1F"));
    builder.add_connection(make_edge("dangling", "A:1F", "B:9F", ConnectionKind::corridor, Availability::open, true));

    const auto built = builder.build();
    CHECK(!built.has_value());
    CHECK(has_issue(built.error(), IssueCode::unknown_endpoint));
    CHECK_EQ(built.error().count(Severity::error), 1_z);
    CHECK(format_report(built.error()).find("B:9F") != std::string::npos);
}

TEST(validation_rejects_malformed_cost_records) {
    const std::vector<Location> locations = {
        make_location("A:1F", "A", "1F"),
        make_location("A:2F", "A", "2F"),
    };

    std::vector<Connection> connections;
    connections.push_back(make_edge("negative-distance", "A:1F", "A:2F", ConnectionKind::corridor, Availability::open,
                                    true, 30.0, -5.0));
    connections.push_back(make_edge("negative-time", "A:2F", "A:1F", ConnectionKind::corridor, Availability::open, true,
                                    -1.0, 10.0));

    Connection over_sheltered = make_edge("over-sheltered", "A:1F", "A:2F", ConnectionKind::corridor, Availability::open,
                                          true, 30.0, 10.0);
    over_sheltered.sheltered_fraction = 1.5;
    connections.push_back(over_sheltered);

    connections.push_back(make_edge("self-loop", "A:1F", "A:1F", ConnectionKind::corridor, Availability::open, true));
    connections.push_back(make_edge("stairs-step-free", "A:1F", "A:2F", ConnectionKind::stairs, Availability::open,
                                    true));

    const ValidationReport report = validate_records(locations, connections);

    CHECK(has_issue(report, IssueCode::negative_distance));
    CHECK(has_issue(report, IssueCode::negative_travel_time));
    CHECK(has_issue(report, IssueCode::invalid_sheltered_fraction));
    CHECK(has_issue(report, IssueCode::self_loop));
    CHECK(has_issue(report, IssueCode::step_free_contradiction));
    CHECK_EQ(report.count(Severity::error), 5_z);
}

TEST(validation_reports_unknown_metadata_as_information) {
    const Network network = sample_network();
    const ValidationReport report = validate_records(network.locations, network.connections);

    CHECK(!report.has_errors());
    CHECK_EQ(report.count(Severity::error), 0_z);
    CHECK_EQ(report.count(Severity::warning), 0_z);
    CHECK_EQ(count_issues(report, IssueCode::unknown_availability), 2_z);
    CHECK_EQ(count_issues(report, IssueCode::unknown_step_free), 2_z);
    CHECK_EQ(count_issues(report, IssueCode::missing_cost), 2_z);
    CHECK_EQ(count_issues(report, IssueCode::closed_connection), 1_z);
    CHECK_EQ(report.count(Severity::info), 7_z);
    CHECK_EQ(std::string_view{report.summary()}, std::string_view{"7 issues: 7 infos"});
}

TEST(validation_warns_about_isolated_locations_without_blocking) {
    GraphBuilder builder;
    builder.add_location(make_location("A:1F", "A", "1F"));
    builder.add_location(make_location("A:2F", "A", "2F"));

    const auto built = builder.build();
    CHECK(built.has_value());
    CHECK_EQ(built->out_degree(node_of(*built, "A:1F")), 0_z);

    const ValidationReport report = builder.validate();
    CHECK_EQ(count_issues(report, IssueCode::isolated_location), 2_z);
    CHECK_EQ(report.count(Severity::error), 0_z);
    CHECK_EQ(report.count(Severity::warning), 2_z);
}

TEST(policies_filter_adjacency_without_copying) {
    const Graph graph = build_sample_graph();
    const NodeId mudd10 = node_of(graph, "Mudd:10F");
    const NodeId mudd11 = node_of(graph, "Mudd:11F");

    // The only way out of Mudd 11F is the closed elevator down.
    CHECK_EQ(graph.out_degree(mudd11), 1_z);
    CHECK(std::ranges::empty(graph.outgoing(mudd11, policy::is_open)));
    CHECK_EQ(std::ranges::distance(graph.outgoing(mudd11, policy::is_closed)), 1);
    CHECK(std::ranges::empty(graph.neighbors_where(mudd11, policy::is_open)));

    // From Mudd 10F both the elevator up and the skybridge passage are open.
    CHECK_EQ(std::ranges::distance(graph.outgoing(mudd10, policy::is_open)), 2);
    CHECK_EQ(std::ranges::distance(graph.incoming(mudd11, policy::is_open)), 1);
}

TEST(graph_build_keeps_all_availability_states) {
    const Graph graph = build_sample_graph();

    // Unknown availability is still an edge in the graph, and it is usable by
    // default; it is not "open" in the strict verified sense.
    const Connection& candidate = graph.connection(edge_of(graph, "cepsr-2f-to-gate"));
    CHECK(candidate.availability == Availability::unknown);
    CHECK(policy::is_available(candidate));
    CHECK(!policy::is_open(candidate));

    // A school closure is retained for reporting but is not usable.
    const Connection& closed = graph.connection(edge_of(graph, "mudd-11f-to-10f-elevator"));
    CHECK(policy::is_closed(closed));
    CHECK(!policy::is_available(closed));

    const Connection& open = graph.connection(edge_of(graph, "cepsr-9f-to-mudd-10f"));
    CHECK(policy::is_available(open));
    CHECK(policy::is_open(open));

    CHECK_EQ(graph.connection_count(), 12_z);
}

TEST(step_free_policy_treats_unknown_accessibility_conservatively) {
    const Graph graph = build_sample_graph();

    CHECK(policy::is_step_free(graph.connection(edge_of(graph, "cepsr-9f-to-mudd-10f"))));
    CHECK(!policy::is_step_free(graph.connection(edge_of(graph, "cepsr-1f-to-2f"))));

    const Connection& gate_edge = graph.connection(edge_of(graph, "cepsr-2f-to-gate"));
    CHECK(policy::is_step_free_unknown(gate_edge));
    CHECK(!policy::is_step_free(gate_edge));
    CHECK(!policy::has_measured_travel_time(gate_edge));
    CHECK(std::ranges::empty(graph.neighbors_where(node_of(graph, "outdoors:gate"), policy::is_step_free)));

    CHECK(policy::is_vertical_transition(graph.connection(edge_of(graph, "mudd-10f-to-11f-elevator"))));
    CHECK(!policy::is_vertical_transition(graph.connection(edge_of(graph, "cepsr-2f-to-lobby"))));
}

TEST(statistics_summarize_coverage) {
    const Graph graph = build_sample_graph();
    const GraphStats stats = graph.stats();

    CHECK_EQ(stats.locations, 9_z);
    CHECK_EQ(stats.connections, 12_z);
    CHECK_EQ(stats.buildings, 5_z);
    CHECK_EQ(stats.floors, 8_z);
    CHECK_EQ(stats.vertical_connections, 10_z);
    CHECK_EQ(stats.open_connections, 9_z);
    CHECK_EQ(stats.closed_connections, 1_z);
    CHECK_EQ(stats.unknown_availability, 2_z);
    CHECK_EQ(stats.step_free_connections, 8_z);
    CHECK_EQ(stats.unknown_step_free, 2_z);
    CHECK_EQ(stats.timed_connections, 10_z);
    CHECK(std::abs(stats.timed_fraction() - 10.0 / 12.0) < 1e-12);
}

TEST(value_semantics_survive_copy_and_move) {
    const Graph original = build_sample_graph();

    Graph copy = original;
    CHECK_EQ(copy.location_count(), original.location_count());
    CHECK_EQ(copy.find_location("CEPSR:9F")->value(), original.find_location("CEPSR:9F")->value());
    CHECK_EQ(std::string_view{copy.connection(edge_of(copy, "cepsr-9f-to-mudd-10f")).id}, "cepsr-9f-to-mudd-10f");
    CHECK(contains_node(copy, copy.neighbors(node_of(copy, "NW:1F")), "Pupin:2F"));
    CHECK_EQ(copy.nodes_on_floor("CEPSR", "2F").size(), 2_z);

    std::optional<Graph> moved;
    moved.emplace(std::move(copy));
    CHECK_EQ(moved->location_count(), 9_z);
    CHECK_EQ(static_cast<std::size_t>(std::ranges::distance(moved->nodes())), 9_z);
    CHECK(contains_node(*moved, moved->neighbors(node_of(*moved, "Mudd:10F")), "CEPSR:9F"));
}

TEST(builder_accepts_ranges_and_stays_reusable) {
    const std::array<Location, 2> locations{
        make_location("A:1F", "A", "1F"),
        make_location("A:2F", "A", "2F"),
    };
    const std::array<Connection, 1> connections{
        make_edge("a-1f-to-2f", "A:1F", "A:2F", ConnectionKind::stairs, Availability::open, false, 15.0),
    };

    GraphBuilder builder;
    builder.add_locations(locations);
    builder.add_connections(connections);
    CHECK_EQ(builder.location_count(), 2_z);
    CHECK_EQ(builder.connection_count(), 1_z);

    const auto first = builder.build();
    const auto second = builder.build();
    CHECK(first.has_value());
    CHECK(second.has_value());
    CHECK_EQ(second->connection_count(), 1_z);
    CHECK_EQ(second->location_count(), 2_z);
}
