#pragma once

// HTTP-independent request handlers for campusroute_server. Each handler takes
// the data cached at startup plus the raw query parameters and returns a status
// code and a JSON body, so the logic can be tested without a socket.

#include "campusroute/graph/graph.hpp"
#include "campusroute/model.hpp"
#include "campusroute/storage/dataset.hpp"
#include "campusroute/storage/error.hpp"
#include "campusroute/storage/sqlite.hpp"

#include <expected>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace campusroute::server {

// Display fields from the location_details table.
struct LocationDetail {
    std::string kind;
    std::string label;
    std::optional<std::string> floor_id;      // floor_index id, when known
    std::optional<std::string> map_point_id;  // map_points id on that floor's drawing
};

struct DirectoryEntry {
    std::string floor_id;
    std::string label;
    std::optional<std::string> room_on_sign;
    std::optional<std::string> target_building;
};

// Raw records as read from the database, before any graph is built.
struct MapData {
    std::vector<Location> locations;
    std::vector<Connection> connections;  // connection_scope::all
    std::map<std::string, LocationDetail, std::less<>> details;  // keyed by location id
    std::vector<storage::floor_record> floors;
    std::vector<DirectoryEntry> directory;
};

// Everything the handlers need; immutable after make_state, so it can be
// shared by concurrent request threads.
struct ApiState {
    MapData data;
    graph::Graph graph;    // built from data, no connections closed
    std::string map_json;  // pre-rendered /api/map body
    // Elevators: groups of locations joined by elevator connections (either
    // direction). Each group is named by its smallest location id.
    std::map<std::string, std::string, std::less<>> elevator_of;  // landing id -> elevator name
    std::map<std::string, std::vector<std::string>, std::less<>> elevator_connections;  // name -> connection ids
};

struct ApiResponse {
    int status{200};
    std::string body;
};

// Query parameters of /api/route; nullopt means the parameter was absent.
struct RouteQuery {
    std::optional<std::string> from;
    std::optional<std::string> to;
    std::optional<std::string> mode;
    std::optional<std::string> closed;
    std::optional<std::string> closed_elevators;  // landing ids; each closes its whole elevator
    bool allow_cuid_street_entry{};
};

[[nodiscard]] std::expected<MapData, storage::StorageError> load_map_data(const storage::Database& database);

// Builds the graph and the cached map body. The error is a readable message.
[[nodiscard]] std::expected<ApiState, std::string> make_state(MapData data);

[[nodiscard]] ApiResponse handle_map(const ApiState& state);
[[nodiscard]] ApiResponse handle_route(const ApiState& state, const RouteQuery& query);

}  // namespace campusroute::server
