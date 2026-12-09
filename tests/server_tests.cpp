#include "api.hpp"
#include "json.hpp"
#include "support/test_framework.hpp"

#include <cstddef>
#include <initializer_list>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace {

using campusroute::Availability;
using campusroute::Connection;
using campusroute::ConnectionKind;
using campusroute::Location;
using campusroute::server::ApiResponse;
using campusroute::server::ApiState;
using campusroute::server::handle_map;
using campusroute::server::handle_route;
using campusroute::server::json_number;
using campusroute::server::json_quote;
using campusroute::server::JsonWriter;
using campusroute::server::LocationDetail;
using campusroute::server::MapData;
using campusroute::server::RouteQuery;

[[nodiscard]] Location place(std::string id, std::string building, std::string floor_label) {
    Location location;
    location.id = std::move(id);
    location.building = std::move(building);
    location.floor_label = std::move(floor_label);
    return location;
}

[[nodiscard]] Connection edge(std::string id, std::string from, std::string to, ConnectionKind kind,
                              std::optional<double> distance, std::optional<double> travel_time,
                              std::optional<double> sheltered, std::optional<bool> step_free = std::nullopt) {
    return Connection{
        .id = std::move(id),
        .from_id = std::move(from),
        .to_id = std::move(to),
        .kind = kind,
        .distance_m = distance,
        .travel_time_s = travel_time,
        .step_free = step_free,
        .sheltered_fraction = sheltered,
        .availability = Availability::unknown,
        .access_requirement = {},
        .source_id = "server-test",
    };
}

// Three ways from A to D, each picked by a different mode:
//   A -a-c-> C -c-d-> D : outdoors, measured 6 s + 6 s = 12 s, step-free
//   A -a-b-> B -b-d-> D : stairs 5 m at 0.5 m/s (10 s) + corridor 14 m (10 s),
//                         fully sheltered, not step-free
//   A -a-h-> H -h-d-> D : passage 28 m (20 s) + corridor 14 m (10 s),
//                         fully sheltered and step-free
// Fastest takes A-C-D (12 s), step-free also A-C-D, weather-protected (only
// sheltered_fraction 1 edges) A-B-D (20 s), and both constraints A-H-D (30 s).
// E hangs off D by a single elevator: 4 m rise at 1 m/s + 20 s wait = 24 s.
[[nodiscard]] ApiState sample_state() {
    MapData data;
    data.locations = {
        place("A", "Mudd", "4F"),
        place("B", "Mudd", "5F"),
        place("C", "Outdoor", "Campus"),
        place("D", "Pupin", "6F"),
        place("E", "Pupin", "7F"),
        place("H", "CEPSR", "9F"),
    };
    data.locations[0].elevation_m = 30.5;
    data.connections = {
        edge("a-b", "A", "B", ConnectionKind::stairs, 5.0, std::nullopt, 1.0, false),
        edge("b-d", "B", "D", ConnectionKind::corridor, 14.0, std::nullopt, 1.0, true),
        edge("a-c", "A", "C", ConnectionKind::outdoor_path, 8.4, 6.0, 0.0, true),
        edge("c-d", "C", "D", ConnectionKind::outdoor_path, 8.4, 6.0, 0.0, true),
        edge("a-h", "A", "H", ConnectionKind::passage, 28.0, std::nullopt, 1.0, true),
        edge("h-d", "H", "D", ConnectionKind::corridor, 14.0, std::nullopt, 1.0, true),
        edge("d-e", "D", "E", ConnectionKind::elevator, 4.0, std::nullopt, 1.0, true),
    };
    data.details.insert_or_assign("A", LocationDetail{.kind = "floor",
                                                      .label = "Mudd \"4F\" entrance",
                                                      .floor_id = "Mudd:4F",
                                                      .map_point_id = std::nullopt});
    data.details.insert_or_assign("D", LocationDetail{.kind = "room",
                                                      .label = "Room 601",
                                                      .floor_id = "Pupin:6F",
                                                      .map_point_id = "room-601"});
    auto state = campusroute::server::make_state(std::move(data));
    CHECK(state.has_value());
    return *std::move(state);
}

// One three-stop elevator, modeled as a direct connection between every pair
// of landings in both directions, plus slow stairs beside it:
//   P1 <-> P2 <-> P3 elevator (P1-P3 direct too), 4 m rise per floor
//   P1 -s12-> P2 -s23-> P3 stairs, 20 m each (40 s each at 0.5 m/s)
//   L -l-p1-> P1 corridor; a second elevator R1 <-> R2 off L
// P1 to P3 takes the direct elevator (8 m + 20 s wait = 28 s) unless the
// elevator is closed, then the stairs (80 s).
[[nodiscard]] ApiState elevator_state() {
    MapData data;
    data.locations = {
        place("L", "Pupin", "1F"),  place("P1", "Pupin", "1F"), place("P2", "Pupin", "2F"),
        place("P3", "Pupin", "3F"), place("R1", "Mudd", "1F"),  place("R2", "Mudd", "2F"),
    };
    data.connections = {
        edge("p1-p2", "P1", "P2", ConnectionKind::elevator, 4.0, std::nullopt, 1.0, true),
        edge("p2-p1", "P2", "P1", ConnectionKind::elevator, 4.0, std::nullopt, 1.0, true),
        edge("p2-p3", "P2", "P3", ConnectionKind::elevator, 4.0, std::nullopt, 1.0, true),
        edge("p3-p2", "P3", "P2", ConnectionKind::elevator, 4.0, std::nullopt, 1.0, true),
        edge("p1-p3", "P1", "P3", ConnectionKind::elevator, 8.0, std::nullopt, 1.0, true),
        edge("p3-p1", "P3", "P1", ConnectionKind::elevator, 8.0, std::nullopt, 1.0, true),
        edge("s12", "P1", "P2", ConnectionKind::stairs, 20.0, std::nullopt, 1.0, false),
        edge("s23", "P2", "P3", ConnectionKind::stairs, 20.0, std::nullopt, 1.0, false),
        edge("l-p1", "L", "P1", ConnectionKind::corridor, 1.4, std::nullopt, 1.0, true),
        edge("l-r1", "L", "R1", ConnectionKind::corridor, 1.4, std::nullopt, 1.0, true),
        edge("r1-r2", "R1", "R2", ConnectionKind::elevator, 4.0, std::nullopt, 1.0, true),
    };
    auto state = campusroute::server::make_state(std::move(data));
    CHECK(state.has_value());
    return *std::move(state);
}

[[nodiscard]] RouteQuery query(std::string from, std::string to, std::optional<std::string> mode = std::nullopt,
                               std::optional<std::string> closed = std::nullopt,
                               std::optional<std::string> closed_elevators = std::nullopt) {
    return RouteQuery{.from = std::move(from),
                      .to = std::move(to),
                      .mode = std::move(mode),
                      .closed = std::move(closed),
                      .closed_elevators = std::move(closed_elevators)};
}

[[nodiscard]] bool contains(std::string_view text, std::string_view part) {
    return text.find(part) != std::string_view::npos;
}

// True when every part occurs in `text`, in the given order.
[[nodiscard]] bool in_order(std::string_view text, std::initializer_list<std::string_view> parts) {
    std::size_t position = 0;
    for (const std::string_view part : parts) {
        position = text.find(part, position);
        if (position == std::string_view::npos) {
            return false;
        }
        position += part.size();
    }
    return true;
}

[[nodiscard]] std::size_t count(std::string_view text, std::string_view part) {
    std::size_t total = 0;
    for (std::size_t position = text.find(part); position != std::string_view::npos;
         position = text.find(part, position + part.size())) {
        ++total;
    }
    return total;
}

}  // namespace

TEST(json_quote_escapes_quotes_backslashes_and_control_characters) {
    CHECK_EQ(json_quote("plain"), std::string{"\"plain\""});
    CHECK_EQ(json_quote("a\"b\\c"), std::string{"\"a\\\"b\\\\c\""});
    CHECK_EQ(json_quote("line\nbreak\ttab\r\b\f"), std::string{"\"line\\nbreak\\ttab\\r\\b\\f\""});
    CHECK_EQ(json_quote(std::string_view{"\x01\x1f", 2}), std::string{"\"\\u0001\\u001f\""});
    CHECK_EQ(json_quote(std::string_view{"nul\0x", 5}), std::string{"\"nul\\u0000x\""});
    CHECK_EQ(json_quote("caf\xc3\xa9"), std::string{"\"caf\xc3\xa9\""});
}

TEST(json_numbers_round_trip_and_reject_non_finite_values) {
    CHECK_EQ(json_number(111.8), std::string{"111.8"});
    CHECK_EQ(json_number(12.0), std::string{"12"});
    CHECK_EQ(json_number(0.1 + 0.2), std::string{"0.30000000000000004"});
    CHECK_EQ(json_number(std::numeric_limits<double>::quiet_NaN()), std::string{"null"});
    CHECK_EQ(json_number(std::numeric_limits<double>::infinity()), std::string{"null"});
    CHECK_EQ(json_number(-std::numeric_limits<double>::infinity()), std::string{"null"});
}

TEST(json_writer_places_commas_and_nulls) {
    JsonWriter json;
    json.begin_object();
    json.key("a").begin_array().integer(1).boolean(true).null().end_array();
    json.key("b").optional_boolean(std::nullopt);
    json.key("c").optional_number(2.5);
    json.key("d").begin_object().end_object();
    json.end_object();
    CHECK_EQ(json.str(), std::string{R"({"a":[1,true,null],"b":null,"c":2.5,"d":{}})"});
}

TEST(map_lists_records_with_nulls_for_unknown_fields) {
    const ApiState state = sample_state();
    const ApiResponse response = handle_map(state);
    CHECK_EQ(response.status, 200);
    const std::string& body = response.body;
    CHECK(contains(body, R"("locations":[)"));
    CHECK(contains(body, R"("connections":[)"));
    CHECK(contains(body, R"("floors":[])"));
    CHECK(contains(body, R"("directory":[])"));
    CHECK(contains(body,
                   "{\"id\":\"A\",\"label\":\"Mudd \\\"4F\\\" entrance\",\"kind\":\"floor\",\"building\":\"Mudd\","
                   "\"floor_label\":\"4F\",\"floor_id\":\"Mudd:4F\",\"map_point_id\":null,\"elevation_m\":30.5}"));
    CHECK(contains(body, R"({"id":"B","label":null,"kind":null,"building":"Mudd","floor_label":"5F",)"
                         R"("floor_id":null,"map_point_id":null,"elevation_m":null})"));
    CHECK(contains(body, R"({"id":"D","label":"Room 601","kind":"room","building":"Pupin","floor_label":"6F",)"
                         R"("floor_id":"Pupin:6F","map_point_id":"room-601","elevation_m":null})"));
    CHECK(contains(body,
                   R"({"id":"a-b","from":"A","to":"B","kind":"stairs","distance_m":5,"travel_time_s":null,)"
                   R"("step_free":false,"sheltered_fraction":1,"availability":"unknown","access_requirement":null})"));
    CHECK_EQ(count(body, R"("access_requirement")"), std::size_t{7});
}

TEST(map_reports_unknown_step_free_as_null) {
    MapData data;
    data.locations = {place("A", "Mudd", "4F"), place("B", "Mudd", "5F")};
    data.connections = {edge("a-b", "A", "B", ConnectionKind::corridor, 1.0, std::nullopt, std::nullopt)};
    const auto state = campusroute::server::make_state(std::move(data));
    CHECK(state.has_value());
    CHECK(contains(handle_map(*state).body, R"("step_free":null,"sheltered_fraction":null,)"));
}

TEST(fastest_route_reports_nodes_legs_and_walking_time) {
    const ApiState state = sample_state();
    const ApiResponse response = handle_route(state, query("A", "D"));
    CHECK_EQ(response.status, 200);
    const std::string& body = response.body;
    CHECK(contains(body, R"({"status":"ok","from":"A","to":"D","mode":"fastest","modes":[],"closed":[],)"));
    CHECK(contains(body, R"("total_time_s":12,"total_distance_m":16.8,"cost":12,"stats":{"expanded":)"));
    CHECK(in_order(body, {R"("nodes":[{"id":"A")", R"({"id":"C","label":null)",
                          R"({"id":"D","label":"Room 601","kind":"room","building":"Pupin","floor_label":"6F",)"
                          R"("floor_id":"Pupin:6F","map_point_id":"room-601","elevation_m":null})",
                          R"("legs":[)", R"({"connection_id":"a-c","from":"A","to":"C","kind":"outdoor_path",)"
                                         R"("time_s":6,"distance_m":8.4,"step_free":true,"sheltered_fraction":0,)"
                                         R"("availability":"unknown","crosses_level":true})",
                          R"({"connection_id":"c-d")"}));
    CHECK_EQ(count(body, R"("connection_id")"), std::size_t{2});
    CHECK(contains(body, R"("frontier_peak":)"));
}

TEST(leg_times_follow_the_engine_estimates_per_kind) {
    const ApiState state = sample_state();
    // Weather-protected route to E: stairs 5 m / 0.5 m/s = 10 s, corridor
    // 14 m / 1.4 m/s = 10 s, elevator 4 m / 1 m/s + 20 s wait = 24 s.
    const ApiResponse response = handle_route(state, query("A", "E", "weather-protected"));
    CHECK_EQ(response.status, 200);
    CHECK(contains(response.body, R"("total_time_s":44,"total_distance_m":23,"cost":44,)"));
    CHECK(in_order(response.body, {R"("connection_id":"a-b")", R"("time_s":10,)", R"("connection_id":"b-d")",
                                   R"("time_s":10,)", R"("connection_id":"d-e")", R"("time_s":24,)"}));
}

TEST(weather_protected_uses_only_fully_sheltered_edges) {
    const ApiState state = sample_state();
    const ApiResponse response = handle_route(state, query("A", "D", "weather-protected"));
    CHECK_EQ(response.status, 200);
    const std::string& body = response.body;
    CHECK(contains(body, R"("mode":"weather-protected","modes":["weather-protected"],)"));
    // A hard filter, not a penalty: cost is the real walking time.
    CHECK(contains(body, R"("total_time_s":20,"total_distance_m":19,"cost":20,)"));
    CHECK(in_order(body, {R"({"connection_id":"a-b")", R"({"connection_id":"b-d")"}));
    CHECK(!contains(body, R"("sheltered_fraction":0,)"));

    // "weather" is the CLI's short spelling for the same mode.
    CHECK_EQ(handle_route(state, query("A", "D", "weather")).body, body);
}

TEST(step_free_avoids_stairs) {
    const ApiState state = sample_state();
    const ApiResponse response = handle_route(state, query("A", "D", "step_free"));
    CHECK_EQ(response.status, 200);
    CHECK(contains(response.body, R"("mode":"step-free","modes":["step-free"],)"));
    CHECK(contains(response.body, R"("total_time_s":12,)"));
    CHECK(!contains(response.body, R"("kind":"stairs")"));
}

TEST(cuid_access_only_allows_street_entry) {
    MapData data;
    data.locations = {place("Street", "Outdoors", "unknown"),
                      place("Lobby", "Pupin", "2F"),
                      place("Upper", "Pupin", "14F")};
    Connection door = edge("street-door", "Street", "Lobby", ConnectionKind::passage,
                           2.0, std::nullopt, 0.0, true);
    door.access_requirement = "Columbia ID required for street-side entry. Check building hours.";
    Connection lift = edge("limited-lift", "Lobby", "Upper", ConnectionKind::elevator,
                           4.0, std::nullopt, 1.0, true);
    lift.access_requirement = "Limited-use lift. Arrange access with Columbia.";
    data.connections = {std::move(door), std::move(lift)};
    const auto state = campusroute::server::make_state(std::move(data));
    CHECK(state.has_value());

    auto request = query("Street", "Lobby");
    CHECK(contains(handle_route(*state, request).body, R"("status":"no_route")"));
    request.allow_cuid_street_entry = true;
    CHECK(contains(handle_route(*state, request).body, R"("connection_id":"street-door")"));

    request.to = "Upper";
    CHECK(contains(handle_route(*state, request).body, R"("status":"no_route")"));
    request.to = "Lobby";
    request.closed = "street-door";
    CHECK(contains(handle_route(*state, request).body, R"("status":"no_route")"));
}

TEST(combined_modes_apply_both_filters) {
    const ApiState state = sample_state();
    const ApiResponse response = handle_route(state, query("A", "D", "step-free,weather-protected"));
    CHECK_EQ(response.status, 200);
    const std::string& body = response.body;
    CHECK(contains(body, R"("mode":"step-free,weather-protected","modes":["step-free","weather-protected"],)"));
    CHECK(contains(body, R"("total_time_s":30,"total_distance_m":42,"cost":30,)"));
    CHECK(in_order(body, {R"({"connection_id":"a-h")", R"({"connection_id":"h-d")"}));

    // Order, repeats, alternate spellings, and an explicit fastest do not
    // change the canonical result.
    for (const char* spelling : {"weather,step_free", "fastest,weather-protected,step-free,step-free"}) {
        CHECK_EQ(handle_route(state, query("A", "D", spelling)).body, body);
    }
}

TEST(closing_an_edge_reroutes) {
    const ApiState state = sample_state();
    const ApiResponse response = handle_route(state, query("A", "D", "fastest", "a-c"));
    CHECK_EQ(response.status, 200);
    const std::string& body = response.body;
    CHECK(contains(body, R"("status":"ok")"));
    CHECK(contains(body, R"("closed":["a-c"])"));
    CHECK(contains(body, R"("total_time_s":20,)"));
    CHECK(in_order(body, {R"({"connection_id":"a-b")", R"({"connection_id":"b-d")"}));
    CHECK(!contains(body, R"("connection_id":"a-c")"));

    // The cached graph is not modified by a request that closes edges.
    CHECK(contains(handle_route(state, query("A", "D")).body, R"("total_time_s":12,)"));
}

TEST(closed_list_ignores_empty_items_and_repeats) {
    const ApiState state = sample_state();
    const ApiResponse response = handle_route(state, query("A", "D", std::nullopt, ",a-c,,a-c,"));
    CHECK_EQ(response.status, 200);
    CHECK(contains(response.body, R"("closed":["a-c"])"));
}

TEST(closing_the_only_way_returns_no_route) {
    const ApiState state = sample_state();
    const ApiResponse response = handle_route(state, query("A", "E", "fastest", "d-e"));
    CHECK_EQ(response.status, 200);
    CHECK(contains(response.body, R"({"status":"no_route","from":"A","to":"E","mode":"fastest","modes":[],)"
                                  R"("closed":["d-e"],"closed_elevators":[],"message":")"));
    CHECK(!contains(response.body, R"("legs")"));
}

TEST(combined_modes_with_a_closure_can_leave_no_route) {
    const ApiState state = sample_state();
    const ApiResponse response = handle_route(state, query("A", "D", "step-free,weather", "h-d"));
    CHECK_EQ(response.status, 200);
    CHECK(contains(response.body, R"({"status":"no_route","from":"A","to":"D","mode":"step-free,weather-protected",)"
                                  R"("modes":["step-free","weather-protected"],"closed":["h-d"],)"));
}

TEST(unknown_node_is_404) {
    const ApiState state = sample_state();
    for (const auto& [from, to] : {std::pair{"A", "Nowhere"}, std::pair{"Nowhere", "D"}}) {
        const ApiResponse response = handle_route(state, query(from, to));
        CHECK_EQ(response.status, 404);
        CHECK(contains(response.body, R"({"status":"error","code":"unknown_node","message":")"));
        CHECK(contains(response.body, "Nowhere"));
    }
}

TEST(bad_requests_are_400) {
    const ApiState state = sample_state();
    const auto expect_invalid = [&](const RouteQuery& request, std::string_view detail) {
        const ApiResponse response = handle_route(state, request);
        CHECK_EQ(response.status, 400);
        CHECK(contains(response.body, R"({"status":"error","code":"invalid_request","message":")"));
        CHECK(contains(response.body, detail));
    };
    expect_invalid(query("A", "D", "teleport"), "teleport");
    expect_invalid(query("A", "D", "step-free,teleport"), "teleport");
    expect_invalid(query("A", "D", "step-free,"), "step-free,");
    expect_invalid(query("A", "D", ""), "unknown mode");
    expect_invalid(query("A", "D", "fastest", "a-c,missing-edge"), "missing-edge");
    expect_invalid(RouteQuery{.from = "A", .to = std::nullopt, .mode = std::nullopt, .closed = std::nullopt,
                              .closed_elevators = std::nullopt},
                   "'to'");
    expect_invalid(RouteQuery{.from = std::nullopt, .to = "D", .mode = std::nullopt, .closed = std::nullopt,
                              .closed_elevators = std::nullopt},
                   "'from'");
    expect_invalid(query("", "D"), "'from'");
}

TEST(open_elevator_is_used_and_echo_is_empty) {
    const ApiState state = elevator_state();
    const ApiResponse response = handle_route(state, query("P1", "P3"));
    CHECK_EQ(response.status, 200);
    CHECK(contains(response.body, R"("closed":[],"closed_elevators":[],"total_time_s":28,)"));
    CHECK(contains(response.body, R"("connection_id":"p1-p3")"));
}

TEST(closing_one_landing_closes_the_whole_elevator) {
    const ApiState state = elevator_state();
    // P2 names the elevator through its smallest landing id, P1; the direct
    // P1-P3 car is closed too, so the route takes both flights of stairs.
    const ApiResponse response = handle_route(state, query("P1", "P3", std::nullopt, std::nullopt, "P2"));
    CHECK_EQ(response.status, 200);
    const std::string& body = response.body;
    CHECK(contains(body, R"("closed":[],"closed_elevators":["P1"],"total_time_s":80,)"));
    CHECK(in_order(body, {R"("connection_id":"s12")", R"("connection_id":"s23")"}));
    CHECK(!contains(body, R"("kind":"elevator")"));

    // Step-free with the elevator closed leaves no way up.
    const ApiResponse step_free = handle_route(state, query("P1", "P3", "step-free", std::nullopt, "P3"));
    CHECK_EQ(step_free.status, 200);
    CHECK(contains(step_free.body, R"({"status":"no_route",)"));
    CHECK(contains(step_free.body, R"("closed_elevators":["P1"],"message":")"));

    // Other elevators stay open, and the cached graph is unchanged.
    CHECK(contains(handle_route(state, query("L", "R2", std::nullopt, std::nullopt, "P1")).body, R"("status":"ok")"));
    CHECK(contains(handle_route(state, query("P1", "P3")).body, R"("total_time_s":28,)"));
}

TEST(closed_elevators_collapse_to_one_name_each) {
    const ApiState state = elevator_state();
    const ApiResponse response = handle_route(state, query("L", "P1", std::nullopt, std::nullopt, ",R2,P3,,P1,R1"));
    CHECK_EQ(response.status, 200);
    CHECK(contains(response.body, R"("closed_elevators":["R1","P1"],)"));
}

TEST(closed_elevators_combine_with_closed_connections) {
    const ApiState state = elevator_state();
    const ApiResponse response = handle_route(state, query("P1", "P3", std::nullopt, "s23", "P2"));
    CHECK_EQ(response.status, 200);
    CHECK(contains(response.body, R"({"status":"no_route","from":"P1","to":"P3","mode":"fastest","modes":[],)"
                                  R"("closed":["s23"],"closed_elevators":["P1"],"message":")"));
}

TEST(closed_elevators_reject_unknown_and_non_elevator_locations) {
    const ApiState state = elevator_state();
    const auto expect_invalid = [&](std::string closed_elevators, std::string_view detail) {
        const ApiResponse response = handle_route(state, query("P1", "P3", std::nullopt, std::nullopt, closed_elevators));
        CHECK_EQ(response.status, 400);
        CHECK(contains(response.body, R"({"status":"error","code":"invalid_request","message":")"));
        CHECK(contains(response.body, detail));
    };
    expect_invalid("Nowhere", "unknown elevator landing 'Nowhere'");
    expect_invalid("P1,L", "'L' is not an elevator landing");
}
