#include "api.hpp"

#include "json.hpp"

#include "campusroute/graph/builder.hpp"
#include "campusroute/graph/validation.hpp"
#include "campusroute/routing/cost.hpp"
#include "campusroute/routing/route.hpp"

#include <algorithm>
#include <format>
#include <string_view>
#include <utility>

namespace campusroute::server {

namespace {

using storage::Row;
using storage::StorageError;
using storage::storage_error_code;

constexpr std::string_view location_details_sql = R"sql(
SELECT location_id, kind, label, floor_id, map_point_id
FROM location_details
ORDER BY location_id
)sql";

constexpr std::string_view directory_sql = R"sql(
SELECT DISTINCT floor_id, label, room_on_sign, target_building
FROM directory_entries
ORDER BY floor_id, label, room_on_sign, target_building
)sql";

[[nodiscard]] std::string_view kind_name(ConnectionKind kind) noexcept {
    switch (kind) {
        case ConnectionKind::corridor:
            return "corridor";
        case ConnectionKind::outdoor_path:
            return "outdoor_path";
        case ConnectionKind::ramp:
            return "ramp";
        case ConnectionKind::stairs:
            return "stairs";
        case ConnectionKind::elevator:
            return "elevator";
        case ConnectionKind::passage:
            return "passage";
    }
    return "unknown";
}

[[nodiscard]] std::string_view availability_name(Availability availability) noexcept {
    switch (availability) {
        case Availability::unknown:
            return "unknown";
        case Availability::open:
            return "open";
        case Availability::closed:
            return "closed";
    }
    return "unknown";
}

// Same spellings as the CLI's parse_mode / parse_modes.
[[nodiscard]] std::optional<TravelMode> parse_mode(std::string_view text) {
    if (text == "fastest") {
        return TravelMode::fastest;
    }
    if (text == "step-free" || text == "step_free") {
        return TravelMode::step_free;
    }
    if (text == "weather" || text == "weather-protected") {
        return TravelMode::weather_protected;
    }
    return std::nullopt;
}

// Comma-separated combination; an empty item is an error, as in the CLI.
[[nodiscard]] std::optional<TravelMode> parse_modes(std::string_view text) {
    TravelMode modes{TravelMode::fastest};
    while (true) {
        const auto comma = text.find(',');
        const auto mode = parse_mode(text.substr(0, comma));
        if (!mode) {
            return std::nullopt;
        }
        modes = modes | *mode;
        if (comma == std::string_view::npos) {
            return modes;
        }
        text.remove_prefix(comma + 1);
    }
}

// The constraint names set in `modes`, in a fixed order; empty for fastest.
[[nodiscard]] std::vector<std::string_view> mode_names(TravelMode modes) {
    std::vector<std::string_view> names;
    if (has_mode(modes, TravelMode::step_free)) {
        names.emplace_back("step-free");
    }
    if (has_mode(modes, TravelMode::weather_protected)) {
        names.emplace_back("weather-protected");
    }
    return names;
}

// Canonical spelling: "fastest", or the constraint names joined with commas.
[[nodiscard]] std::string mode_name(TravelMode modes) {
    std::string name;
    for (const std::string_view part : mode_names(modes)) {
        if (!name.empty()) {
            name.push_back(',');
        }
        name += part;
    }
    return name.empty() ? std::string{"fastest"} : name;
}

[[nodiscard]] std::optional<std::string> owned(std::optional<std::string_view> text) {
    return text.has_value() ? std::optional<std::string>{std::string{*text}} : std::nullopt;
}

// Runs `sql` and calls `on_row` for each row.
template <class OnRow>
[[nodiscard]] std::expected<void, StorageError> for_each_row(const storage::Database& database, std::string_view sql,
                                                             OnRow on_row) {
    auto statement = database.prepare(sql);
    if (!statement) {
        return std::unexpected(statement.error());
    }
    while (true) {
        auto has_row = statement->step();
        if (!has_row) {
            return std::unexpected(has_row.error());
        }
        if (!*has_row) {
            return {};
        }
        if (auto mapped = on_row(statement->row()); !mapped) {
            return mapped;
        }
    }
}

[[nodiscard]] StorageError null_value(std::string_view table, std::string_view column) {
    return StorageError{
        .code = storage_error_code::invalid_value,
        .sqlite_code = 0,
        .message = std::format("{}.{} is NULL", table, column),
    };
}

void write_location(JsonWriter& json, const Location& location, const MapData& data) {
    const auto detail = data.details.find(location.id);
    json.begin_object();
    json.key("id").string(location.id);
    json.key("label");
    if (detail != data.details.end()) {
        json.string(detail->second.label);
    } else {
        json.null();
    }
    json.key("kind");
    if (detail != data.details.end()) {
        json.string(detail->second.kind);
    } else {
        json.null();
    }
    json.key("building").string(location.building);
    json.key("floor_label").string(location.floor_label);
    json.key("floor_id");
    if (detail != data.details.end()) {
        json.optional_string(detail->second.floor_id);
    } else {
        json.null();
    }
    json.key("map_point_id");
    if (detail != data.details.end()) {
        json.optional_string(detail->second.map_point_id);
    } else {
        json.null();
    }
    json.key("elevation_m").optional_number(location.elevation_m);
    json.end_object();
}

void write_optional_text(JsonWriter& json, const std::string& text) {
    // The model stores a NULL access_requirement as an empty string.
    if (text.empty()) {
        json.null();
    } else {
        json.string(text);
    }
}

[[nodiscard]] std::string render_map(const MapData& data) {
    JsonWriter json;
    json.begin_object();

    json.key("locations").begin_array();
    for (const Location& location : data.locations) {
        write_location(json, location, data);
    }
    json.end_array();

    json.key("connections").begin_array();
    for (const Connection& connection : data.connections) {
        json.begin_object();
        json.key("id").string(connection.id);
        json.key("from").string(connection.from_id);
        json.key("to").string(connection.to_id);
        json.key("kind").string(kind_name(connection.kind));
        json.key("distance_m").optional_number(connection.distance_m);
        json.key("travel_time_s").optional_number(connection.travel_time_s);
        json.key("step_free").optional_boolean(connection.step_free);
        json.key("sheltered_fraction").optional_number(connection.sheltered_fraction);
        json.key("availability").string(availability_name(connection.availability));
        json.key("access_requirement");
        write_optional_text(json, connection.access_requirement);
        json.end_object();
    }
    json.end_array();

    json.key("floors").begin_array();
    for (const storage::floor_record& floor : data.floors) {
        json.begin_object();
        json.key("id").string(floor.id);
        json.key("building").string(floor.building);
        json.key("floor_label").string(floor.floor_label);
        json.key("map_mode").string(floor.map_mode);
        json.key("has_drawing").boolean(floor.has_drawing);
        json.end_object();
    }
    json.end_array();

    json.key("directory").begin_array();
    for (const DirectoryEntry& entry : data.directory) {
        json.begin_object();
        json.key("floor_id").string(entry.floor_id);
        json.key("label").string(entry.label);
        json.key("room_on_sign").optional_string(entry.room_on_sign);
        json.key("target_building").optional_string(entry.target_building);
        json.end_object();
    }
    json.end_array();

    json.end_object();
    return json.str();
}

[[nodiscard]] ApiResponse error_response(int status, std::string_view code, std::string_view message) {
    JsonWriter json;
    json.begin_object();
    json.key("status").string("error");
    json.key("code").string(code);
    json.key("message").string(message);
    json.end_object();
    return ApiResponse{.status = status, .body = json.str()};
}

// Calls visit(item) for each non-empty item of a comma-separated list and
// stops at the first error visit returns.
template <typename Visit>
[[nodiscard]] std::optional<ApiResponse> for_each_item(std::string_view list, Visit visit) {
    while (true) {
        const auto comma = list.find(',');
        const std::string_view item = list.substr(0, comma);
        if (!item.empty()) {
            if (auto error = visit(item)) {
                return error;
            }
        }
        if (comma == std::string_view::npos) {
            return std::nullopt;
        }
        list.remove_prefix(comma + 1);
    }
}

// Union-find over elevator connections; see ApiState::elevator_of.
void index_elevators(ApiState& state) {
    std::map<std::string, std::string, std::less<>> parent;
    const auto find = [&parent](std::string node) {
        std::string root = node;
        while (parent.at(root) != root) {
            root = parent.at(root);
        }
        while (node != root) {
            std::string next = parent.at(node);
            parent[node] = root;
            node = std::move(next);
        }
        return root;
    };
    for (const Connection& connection : state.data.connections) {
        if (connection.kind != ConnectionKind::elevator) {
            continue;
        }
        parent.try_emplace(connection.from_id, connection.from_id);
        parent.try_emplace(connection.to_id, connection.to_id);
        std::string a = find(connection.from_id);
        std::string b = find(connection.to_id);
        // Keep the smaller id as the root so it names the elevator.
        if (b < a) {
            std::swap(a, b);
        }
        if (a != b) {
            parent[b] = a;
        }
    }
    // find() only reassigns existing entries, so iterating stays valid.
    for (const auto& entry : parent) {
        state.elevator_of.insert_or_assign(entry.first, find(entry.first));
    }
    for (const Connection& connection : state.data.connections) {
        if (connection.kind == ConnectionKind::elevator) {
            state.elevator_connections[state.elevator_of.at(connection.from_id)].push_back(connection.id);
        }
    }
}

void write_request_echo(JsonWriter& json, const std::string& from, const std::string& to, TravelMode mode,
                        const std::vector<std::string>& closed, const std::vector<std::string>& closed_elevators) {
    json.key("from").string(from);
    json.key("to").string(to);
    json.key("mode").string(mode_name(mode));
    json.key("modes").begin_array();
    for (const std::string_view name : mode_names(mode)) {
        json.string(name);
    }
    json.end_array();
    json.key("closed").begin_array();
    for (const std::string& id : closed) {
        json.string(id);
    }
    json.end_array();
    json.key("closed_elevators").begin_array();
    for (const std::string& id : closed_elevators) {
        json.string(id);
    }
    json.end_array();
}

}  // namespace

std::expected<MapData, StorageError> load_map_data(const storage::Database& database) {
    if (auto schema = storage::verify_schema(database); !schema) {
        return std::unexpected(schema.error());
    }

    MapData data;

    auto locations = storage::read_locations(database);
    if (!locations) {
        return std::unexpected(locations.error());
    }
    data.locations = std::move(*locations);

    auto connections = storage::read_connections(database, storage::connection_scope::all);
    if (!connections) {
        return std::unexpected(connections.error());
    }
    data.connections = std::move(*connections);

    auto floors = storage::read_floor_index(database);
    if (!floors) {
        return std::unexpected(floors.error());
    }
    data.floors = std::move(*floors);

    auto details = for_each_row(database, location_details_sql, [&](const Row& row) -> std::expected<void, StorageError> {
        const auto id = row.text("location_id");
        const auto kind = row.text("kind");
        const auto label = row.text("label");
        if (!id || !kind || !label) {
            return std::unexpected(null_value("location_details", !id ? "location_id" : !kind ? "kind" : "label"));
        }
        data.details.insert_or_assign(std::string{*id}, LocationDetail{
                                                            .kind = std::string{*kind},
                                                            .label = std::string{*label},
                                                            .floor_id = owned(row.text("floor_id")),
                                                            .map_point_id = owned(row.text("map_point_id")),
                                                        });
        return {};
    });
    if (!details) {
        return std::unexpected(details.error());
    }

    auto directory = for_each_row(database, directory_sql, [&](const Row& row) -> std::expected<void, StorageError> {
        const auto floor_id = row.text("floor_id");
        const auto label = row.text("label");
        if (!floor_id || !label) {
            return std::unexpected(null_value("directory_entries", !floor_id ? "floor_id" : "label"));
        }
        data.directory.push_back(DirectoryEntry{
            .floor_id = std::string{*floor_id},
            .label = std::string{*label},
            .room_on_sign = owned(row.text("room_on_sign")),
            .target_building = owned(row.text("target_building")),
        });
        return {};
    });
    if (!directory) {
        return std::unexpected(directory.error());
    }

    return data;
}

std::expected<ApiState, std::string> make_state(MapData data) {
    auto graph = graph::make_graph(data.locations, data.connections);
    if (!graph) {
        return std::unexpected(graph::format_report(graph.error()));
    }
    std::string map_json = render_map(data);
    ApiState state{.data = std::move(data),
                   .graph = std::move(*graph),
                   .map_json = std::move(map_json),
                   .elevator_of = {},
                   .elevator_connections = {}};
    index_elevators(state);
    return state;
}

ApiResponse handle_map(const ApiState& state) {
    return ApiResponse{.status = 200, .body = state.map_json};
}

ApiResponse handle_route(const ApiState& state, const RouteQuery& query) {
    if (!query.from || query.from->empty()) {
        return error_response(400, "invalid_request", "missing required parameter 'from'");
    }
    if (!query.to || query.to->empty()) {
        return error_response(400, "invalid_request", "missing required parameter 'to'");
    }

    TravelMode mode = TravelMode::fastest;
    if (query.mode.has_value()) {
        const auto parsed = parse_modes(*query.mode);
        if (!parsed) {
            return error_response(400, "invalid_request",
                                  std::format("unknown mode '{}'; expected fastest, step-free, weather-protected, "
                                              "or a comma-separated combination",
                                              *query.mode));
        }
        mode = *parsed;
    }

    // Comma-separated connection ids; empty items are ignored, repeats collapse.
    std::vector<std::string> closed;
    if (query.closed.has_value()) {
        auto error = for_each_item(*query.closed, [&](std::string_view item) -> std::optional<ApiResponse> {
            if (!state.graph.find_connection(item)) {
                return error_response(400, "invalid_request", std::format("unknown connection id '{}'", item));
            }
            if (std::ranges::find(closed, item) == closed.end()) {
                closed.emplace_back(item);
            }
            return std::nullopt;
        });
        if (error) {
            return *error;
        }
    }

    // Comma-separated elevator landings; each one closes every elevator
    // connection of its elevator. Echoed as elevator names, one per elevator.
    std::vector<std::string> closed_elevators;
    if (query.closed_elevators.has_value()) {
        auto error = for_each_item(*query.closed_elevators, [&](std::string_view item) -> std::optional<ApiResponse> {
            const auto elevator = state.elevator_of.find(item);
            if (elevator == state.elevator_of.end()) {
                return error_response(400, "invalid_request",
                                      state.graph.find_location(item)
                                          ? std::format("location '{}' is not an elevator landing", item)
                                          : std::format("unknown elevator landing '{}'", item));
            }
            if (std::ranges::find(closed_elevators, elevator->second) == closed_elevators.end()) {
                closed_elevators.push_back(elevator->second);
            }
            return std::nullopt;
        });
        if (error) {
            return *error;
        }
    }

    std::vector<std::string_view> closed_ids{closed.begin(), closed.end()};
    for (const std::string& elevator : closed_elevators) {
        const auto& ids = state.elevator_connections.at(elevator);
        closed_ids.insert(closed_ids.end(), ids.begin(), ids.end());
    }
    std::ranges::sort(closed_ids);

    // Closing an edge never changes the graph's shape, only its availability,
    // so the rebuilt graph validates exactly as the cached one did.
    std::optional<graph::Graph> rebuilt;
    if (!closed_ids.empty()) {
        std::vector<Connection> connections = state.data.connections;
        for (Connection& connection : connections) {
            if (std::ranges::binary_search(closed_ids, std::string_view{connection.id})) {
                connection.availability = Availability::closed;
            }
        }
        auto graph = graph::make_graph(state.data.locations, std::move(connections));
        if (!graph) {
            return error_response(500, "internal_error", graph::format_report(graph.error()));
        }
        rebuilt = std::move(*graph);
    }
    const graph::Graph& graph = rebuilt.has_value() ? *rebuilt : state.graph;

    const routing::RouteOptions options{.mode = mode,
                                        .allow_cuid_street_entry = query.allow_cuid_street_entry};
    auto route = routing::route_between(graph, *query.from, *query.to, options);
    if (!route) {
        const routing::RoutingError& error = route.error();
        switch (error.code) {
            case routing::routing_error_code::unknown_node:
                return error_response(404, "unknown_node", error.message);
            case routing::routing_error_code::no_path: {
                JsonWriter json;
                json.begin_object();
                json.key("status").string("no_route");
                write_request_echo(json, *query.from, *query.to, mode, closed, closed_elevators);
                json.key("message").string(error.message);
                json.end_object();
                return ApiResponse{.status = 200, .body = json.str()};
            }
            case routing::routing_error_code::invalid_options:
                break;
        }
        return error_response(500, "internal_error", routing::format_error(error));
    }

    // Leg times come from the engine's own cost rule (measured travel_time_s,
    // else the kind-specific estimate). Travel modes are hard filters only, so
    // the sum equals Route::cost; cost is still reported as the engine's value.
    std::vector<double> leg_times;
    leg_times.reserve(route->edges.size());
    double total_time = 0.0;
    std::optional<double> total_distance = 0.0;
    for (const graph::EdgeId edge : route->edges) {
        const auto time = routing::edge_cost(graph, edge, options);
        if (!time) {
            return error_response(500, "internal_error",
                                  std::format("connection '{}' on the route has no walking time",
                                              graph.connection(edge).id));
        }
        leg_times.push_back(*time);
        total_time += *time;
        const auto& distance = graph.connection(edge).distance_m;
        if (total_distance.has_value() && distance.has_value()) {
            *total_distance += *distance;
        } else {
            total_distance.reset();
        }
    }

    JsonWriter json;
    json.begin_object();
    json.key("status").string("ok");
    write_request_echo(json, *query.from, *query.to, mode, closed, closed_elevators);
    json.key("total_time_s").number(total_time);
    json.key("total_distance_m").optional_number(total_distance);
    json.key("cost").number(route->cost);
    json.key("stats").begin_object();
    json.key("expanded").integer(route->stats.expanded);
    json.key("frontier_peak").integer(route->stats.frontier_peak);
    json.end_object();

    json.key("nodes").begin_array();
    for (const graph::NodeId node : route->nodes) {
        write_location(json, graph.location(node), state.data);
    }
    json.end_array();

    json.key("legs").begin_array();
    for (std::size_t index = 0; index < route->edges.size(); ++index) {
        const graph::EdgeId edge = route->edges[index];
        const Connection& connection = graph.connection(edge);
        json.begin_object();
        json.key("connection_id").string(connection.id);
        json.key("from").string(connection.from_id);
        json.key("to").string(connection.to_id);
        json.key("kind").string(kind_name(connection.kind));
        json.key("time_s").number(leg_times[index]);
        json.key("distance_m").optional_number(connection.distance_m);
        json.key("step_free").optional_boolean(connection.step_free);
        json.key("sheltered_fraction").optional_number(connection.sheltered_fraction);
        json.key("availability").string(availability_name(connection.availability));
        json.key("crosses_level").boolean(graph.crosses_level(edge));
        json.end_object();
    }
    json.end_array();

    json.end_object();
    return ApiResponse{.status = 200, .body = json.str()};
}

}  // namespace campusroute::server
