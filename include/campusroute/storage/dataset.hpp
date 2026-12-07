#pragma once

#include "campusroute/graph/graph.hpp"
#include "campusroute/model.hpp"
#include "campusroute/storage/error.hpp"
#include "campusroute/storage/sqlite.hpp"

#include <array>
#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace campusroute::storage {

// Which rows of the connections table are turned into graph edges.
enum class connection_scope : std::uint8_t {
    all,           // every candidate connection, including unknown/closed ones
    verified_open  // only the rows exposed by the verified_open_connections view
};

struct load_options {
    connection_scope scope{connection_scope::all};
    // School convention: unknown availability means no closure has been
    // announced, so the graph treats it as open. Set false to preserve the
    // raw unknown value for analysis.
    bool treat_unknown_as_open{true};
};

struct floor_record {
    std::string id;
    std::string building;
    std::string floor_label;
    std::string map_mode;
    std::optional<std::int64_t> reference_page;
    bool has_drawing{};
    std::int64_t map_point_count{};
};

// Objects the graph/UI storage queries rely on. Kept as a compile-time span so
// verify_schema can run the same check for every caller without allocating.
inline constexpr std::array<std::string_view, 9> required_schema_objects{
    "sources",
    "locations",
    "connections",
    "location_details",
    "floor_index",
    "floor_maps",
    "map_points",
    "directory_entries",
    "verified_open_connections",
};

[[nodiscard]] std::expected<void, StorageError> verify_schema(
    const Database& database,
    std::span<const std::string_view> required = std::span<const std::string_view>{required_schema_objects});

[[nodiscard]] std::expected<std::vector<Location>, StorageError> read_locations(const Database& database);

[[nodiscard]] std::expected<std::vector<Connection>, StorageError> read_connections(
    const Database& database, connection_scope scope = connection_scope::all);

[[nodiscard]] std::expected<std::vector<floor_record>, StorageError> read_floor_index(const Database& database);

// Reads locations and connections and runs the graph builder. Schema errors,
// SQL errors, and graph validation errors all come back as StorageError; the
// validation message contains the formatted report.
[[nodiscard]] std::expected<graph::Graph, StorageError> load_graph(const Database& database,
                                                                  load_options options = {});

}  // namespace campusroute::storage
