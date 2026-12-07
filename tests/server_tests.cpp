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

// Two ways from A to D:
//   A -a-b-> B -b-d-> D : 14 m + 14 m at 1.4 m/s = 20 s, sheltered 0.5 then 1.0
//   A -a-c-> C -c-d-> D : 6 s + 6 s = 12 s, fully outdoors
// Fastest takes A-C-D (12 s). Weather mode (penalty 2) weighs A-C-D as
// 6*3 + 6*3 = 36 and A-B-D as 10*2 + 10*1 = 30, so it takes A-B-D with a cost
// of 30 but a real walking time of 20 s. E hangs off D by a single edge.
[[nodiscard]] ApiState sample_state() {
    MapData data;
    data.locations = {
        place("A", "Mudd", "4F"),
        place("B", "Mudd", "5F"),
        place("C", "Outdoor", "Campus"),
        place("D", "Pupin", "6F"),
        place("E", "Pupin", "7F"),
    };
    data.connections = {
        edge("a-b", "A", "B", ConnectionKind::stairs, 14.0, std::nullopt, 0.5),
        edge("b-d", "B", "D", ConnectionKind::corridor, 14.0, std::nullopt, 1.0, true),
        edge("a-c", "A", "C", ConnectionKind::outdoor_path, 8.4, 6.0, 0.0),
        edge("c-d", "C", "D", ConnectionKind::outdoor_path, 8.4, 6.0, 0.0),
        edge("d-e", "D", "E", ConnectionKind::elevator, 7.0, std::nullopt, 1.0),
    };
    data.details.insert_or_assign("A", LocationDetail{.kind = "floor", .label = "Mudd \"4F\" entrance"});
    data.details.insert_or_assign("D", LocationDetail{.kind = "floor", .label = "Pupin 6F"});
    auto state = campusroute::server::make_state(std::move(data));
    CHECK(state.has_value());
    return *std::move(state);
}

[[nodiscard]] RouteQuery query(std::string from, std::string to, std::optional<std::string> mode = std::nullopt,
                               std::optional<std::string> closed = std::nullopt) {
    return RouteQuery{.from = std::move(from), .to = std::move(to), .mode = std::move(mode), .closed = std::move(closed)};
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
    CHECK(contains(body, R"({"id":"A","label":"Mudd \"4F\" entrance","kind":"floor","building":"Mudd","floor_label":"4F"})"));
    CHECK(contains(body, R"({"id":"B","label":null,"kind":null,"building":"Mudd","floor_label":"5F"})"));
    CHECK(contains(body,
                   R"({"id":"a-b","from":"A","to":"B","kind":"stairs","distance_m":14,"travel_time_s":null,)"
                   R"("step_free":null,"sheltered_fraction":0.5,"availability":"unknown","access_requirement":null})"));
    CHECK(contains(body, R"("id":"b-d","from":"B","to":"D","kind":"corridor","distance_m":14,"travel_time_s":null,)"
                         R"("step_free":true,)"));
    CHECK_EQ(count(body, R"("access_requirement")"), std::size_t{5});
}

TEST(fastest_route_reports_nodes_legs_and_walking_time) {
    const ApiState state = sample_state();
    const ApiResponse response = handle_route(state, query("A", "D"));
    CHECK_EQ(response.status, 200);
    const std::string& body = response.body;
    CHECK(contains(body, R"({"status":"ok","from":"A","to":"D","mode":"fastest","closed":[],)"));
    CHECK(contains(body, R"("total_time_s":12,"total_distance_m":16.8,"cost":12,"stats":{"expanded":)"));
    CHECK(in_order(body, {R"("nodes":[{"id":"A")", R"({"id":"C","label":null)", R"({"id":"D","label":"Pupin 6F")",
                          R"("legs":[)", R"({"connection_id":"a-c","from":"A","to":"C","kind":"outdoor_path",)"
                                         R"("time_s":6,"distance_m":8.4,"step_free":null,"sheltered_fraction":0,)"
                                         R"("availability":"unknown","crosses_level":true})",
                          R"({"connection_id":"c-d")"}));
    CHECK_EQ(count(body, R"("connection_id")"), std::size_t{2});
    CHECK(contains(body, R"("frontier_peak":)"));
}

TEST(weather_route_cost_is_a_weight_not_the_walking_time) {
    const ApiState state = sample_state();
    const ApiResponse response = handle_route(state, query("A", "D", "weather-protected"));
    CHECK_EQ(response.status, 200);
    const std::string& body = response.body;
    CHECK(contains(body, R"("mode":"weather-protected")"));
    CHECK(contains(body, R"("total_time_s":20,"total_distance_m":28,"cost":30,)"));
    CHECK(in_order(body, {R"({"connection_id":"a-b")", R"("time_s":10,)", R"({"connection_id":"b-d")",
                          R"("time_s":10,)"}));

    // "weather" is the CLI's short spelling for the same mode.
    CHECK_EQ(handle_route(state, query("A", "D", "weather")).body, body);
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
    CHECK(contains(response.body,
                   R"({"status":"no_route","from":"A","to":"E","mode":"fastest","closed":["d-e"],"message":")"));
    CHECK(!contains(response.body, R"("legs")"));
}

TEST(step_free_with_unverified_edges_returns_no_route) {
    const ApiState state = sample_state();
    const ApiResponse response = handle_route(state, query("A", "D", "step_free"));
    CHECK_EQ(response.status, 200);
    CHECK(contains(response.body, R"({"status":"no_route","from":"A","to":"D","mode":"step-free",)"));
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
    expect_invalid(query("A", "D", "fastest", "a-c,missing-edge"), "missing-edge");
    expect_invalid(RouteQuery{.from = "A", .to = std::nullopt, .mode = std::nullopt, .closed = std::nullopt}, "'to'");
    expect_invalid(RouteQuery{.from = std::nullopt, .to = "D", .mode = std::nullopt, .closed = std::nullopt}, "'from'");
    expect_invalid(query("", "D"), "'from'");
}
