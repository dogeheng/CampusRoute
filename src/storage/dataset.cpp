#include "campusroute/storage/dataset.hpp"

#include "campusroute/graph/builder.hpp"
#include "campusroute/graph/validation.hpp"

#include <array>
#include <cstdint>
#include <format>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace campusroute::storage {
namespace {

class mapping_error : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

constexpr std::string_view location_sql = R"sql(
SELECT id, building, floor_label, x_m, y_m, elevation_m
FROM locations
ORDER BY id
)sql";

constexpr std::string_view connection_sql = R"sql(
SELECT id, from_id, to_id, kind, distance_m, travel_time_s, step_free,
       sheltered_fraction, availability, access_requirement, source_id
FROM connections
ORDER BY id
)sql";

constexpr std::string_view verified_connection_sql = R"sql(
SELECT id, from_id, to_id, kind, distance_m, travel_time_s, step_free,
       sheltered_fraction, availability, access_requirement, source_id
FROM verified_open_connections
ORDER BY id
)sql";

constexpr std::string_view floor_index_sql = R"sql(
SELECT f.id, f.building, f.floor_label, f.map_mode, f.reference_page,
       CASE WHEN m.floor_id IS NULL THEN 0 ELSE 1 END AS has_drawing,
       (SELECT COUNT(*) FROM map_points AS p WHERE p.floor_id = f.id) AS map_point_count
FROM floor_index AS f
LEFT JOIN floor_maps AS m ON m.floor_id = f.id
ORDER BY f.building, f.floor_label
)sql";

constexpr std::string_view schema_probe_sql =
    "SELECT 1 FROM sqlite_master WHERE name = ?1 AND type IN ('table', 'view') LIMIT 1";

[[nodiscard]] std::string required_text(const Row& row, std::string_view column) {
    const auto value = row.text(column);
    if (!value.has_value()) {
        throw mapping_error{std::format("column '{}' is NULL", column)};
    }
    return std::string{*value};
}

[[nodiscard]] std::string optional_text(const Row& row, std::string_view column) {
    const auto value = row.text(column);
    return value.has_value() ? std::string{*value} : std::string{};
}

[[nodiscard]] ConnectionKind connection_kind_from(std::string_view value) {
    constexpr std::array<std::pair<std::string_view, ConnectionKind>, 6> kinds{{
        {"corridor", ConnectionKind::corridor},
        {"outdoor_path", ConnectionKind::outdoor_path},
        {"ramp", ConnectionKind::ramp},
        {"stairs", ConnectionKind::stairs},
        {"elevator", ConnectionKind::elevator},
        {"passage", ConnectionKind::passage},
    }};
    for (const auto& [name, kind] : kinds) {
        if (name == value) {
            return kind;
        }
    }
    throw mapping_error{std::format("unknown connection kind '{}'", value)};
}

[[nodiscard]] Availability availability_from(std::string_view value) {
    if (value == "unknown") {
        return Availability::unknown;
    }
    if (value == "open") {
        return Availability::open;
    }
    if (value == "closed") {
        return Availability::closed;
    }
    throw mapping_error{std::format("unknown availability '{}'", value)};
}

}  // namespace

std::expected<void, StorageError> verify_schema(const Database& database,
                                                std::span<const std::string_view> required) {
    auto statement = database.prepare(schema_probe_sql);
    if (!statement) {
        return std::unexpected(statement.error());
    }

    std::vector<std::string> missing;
    for (const std::string_view object : required) {
        auto reset = statement->reset();
        if (!reset) {
            return std::unexpected(reset.error());
        }
        auto bound = statement->bind(1, object);
        if (!bound) {
            return std::unexpected(bound.error());
        }
        auto has_row = statement->step();
        if (!has_row) {
            return std::unexpected(has_row.error());
        }
        if (!*has_row) {
            missing.emplace_back(object);
        }
    }

    if (!missing.empty()) {
        std::string listed;
        for (const std::string& name : missing) {
            if (!listed.empty()) {
                listed += ", ";
            }
            listed += name;
        }
        return std::unexpected(StorageError{
            .code = storage_error_code::schema_missing,
            .sqlite_code = 0,
            .message = std::format("database is missing required objects: {}", listed),
        });
    }
    return {};
}

std::expected<std::vector<Location>, StorageError> read_locations(const Database& database) {
    try {
        auto statement = database.prepare(location_sql);
        if (!statement) {
            return std::unexpected(statement.error());
        }

        std::vector<Location> locations;
        while (true) {
            auto has_row = statement->step();
            if (!has_row) {
                return std::unexpected(has_row.error());
            }
            if (!*has_row) {
                break;
            }

            const Row row = statement->row();
            Location location;
            location.id = required_text(row, "id");
            location.building = required_text(row, "building");
            location.floor_label = required_text(row, "floor_label");
            location.x_m = row.real("x_m");
            location.y_m = row.real("y_m");
            location.elevation_m = row.real("elevation_m");
            locations.push_back(std::move(location));
        }
        return locations;
    } catch (const mapping_error& error) {
        return std::unexpected(StorageError{
            .code = storage_error_code::invalid_value,
            .sqlite_code = 0,
            .message = error.what(),
        });
    }
}

std::expected<std::vector<Connection>, StorageError> read_connections(const Database& database,
                                                                      connection_scope scope) {
    try {
        const std::string_view sql = scope == connection_scope::verified_open ? verified_connection_sql
                                                                              : connection_sql;
        auto statement = database.prepare(sql);
        if (!statement) {
            return std::unexpected(statement.error());
        }

        std::vector<Connection> connections;
        while (true) {
            auto has_row = statement->step();
            if (!has_row) {
                return std::unexpected(has_row.error());
            }
            if (!*has_row) {
                break;
            }

            const Row row = statement->row();
            Connection connection;
            connection.id = required_text(row, "id");
            connection.from_id = required_text(row, "from_id");
            connection.to_id = required_text(row, "to_id");
            connection.kind = connection_kind_from(required_text(row, "kind"));
            connection.distance_m = row.real("distance_m");
            connection.travel_time_s = row.real("travel_time_s");
            connection.step_free = row.boolean("step_free");
            connection.sheltered_fraction = row.real("sheltered_fraction");
            connection.availability = availability_from(required_text(row, "availability"));
            connection.access_requirement = optional_text(row, "access_requirement");
            connection.source_id = optional_text(row, "source_id");
            connections.push_back(std::move(connection));
        }
        return connections;
    } catch (const mapping_error& error) {
        return std::unexpected(StorageError{
            .code = storage_error_code::invalid_value,
            .sqlite_code = 0,
            .message = error.what(),
        });
    }
}

std::expected<std::vector<floor_record>, StorageError> read_floor_index(const Database& database) {
    try {
        auto statement = database.prepare(floor_index_sql);
        if (!statement) {
            return std::unexpected(statement.error());
        }

        std::vector<floor_record> floors;
        while (true) {
            auto has_row = statement->step();
            if (!has_row) {
                return std::unexpected(has_row.error());
            }
            if (!*has_row) {
                break;
            }

            const Row row = statement->row();
            floor_record floor;
            floor.id = required_text(row, "id");
            floor.building = required_text(row, "building");
            floor.floor_label = required_text(row, "floor_label");
            floor.map_mode = required_text(row, "map_mode");
            floor.reference_page = row.integer("reference_page");
            floor.has_drawing = row.boolean("has_drawing").value_or(false);
            floor.map_point_count = row.integer("map_point_count").value_or(0);
            floors.push_back(std::move(floor));
        }
        return floors;
    } catch (const mapping_error& error) {
        return std::unexpected(StorageError{
            .code = storage_error_code::invalid_value,
            .sqlite_code = 0,
            .message = error.what(),
        });
    }
}

std::expected<graph::Graph, StorageError> load_graph(const Database& database, load_options options) {
    auto schema = verify_schema(database);
    if (!schema) {
        return std::unexpected(schema.error());
    }

    auto locations = read_locations(database);
    if (!locations) {
        return std::unexpected(locations.error());
    }

    auto connections = read_connections(database, options.scope);
    if (!connections) {
        return std::unexpected(connections.error());
    }

    if (options.treat_unknown_as_open) {
        for (Connection& connection : *connections) {
            if (connection.availability == Availability::unknown) {
                connection.availability = Availability::open;
            }
        }
    }

    auto graph = graph::make_graph(std::move(*locations), std::move(*connections));
    if (!graph) {
        return std::unexpected(StorageError{
            .code = storage_error_code::graph_invalid,
            .sqlite_code = 0,
            .message = graph::format_report(graph.error()),
        });
    }
    return std::move(*graph);
}

}  // namespace campusroute::storage
