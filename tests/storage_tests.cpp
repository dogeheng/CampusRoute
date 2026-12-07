#include "campusroute/graph/graph.hpp"
#include "campusroute/storage/dataset.hpp"
#include "campusroute/storage/error.hpp"
#include "campusroute/storage/sqlite.hpp"
#include "support/test_framework.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <format>
#include <fstream>
#include <iterator>
#include <optional>
#include <ranges>
#include <source_location>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#ifndef CAMPUSROUTE_SCHEMA_FILE
#error "CAMPUSROUTE_SCHEMA_FILE must be defined for the storage tests"
#endif

#ifndef CAMPUSROUTE_TEST_TEMP_DIR
#define CAMPUSROUTE_TEST_TEMP_DIR "."
#endif

namespace {

using campusroute::Availability;
using campusroute::Connection;
using campusroute::ConnectionKind;
using campusroute::Location;
using campusroute::storage::connection_scope;
using campusroute::storage::Database;
using campusroute::storage::load_graph;
using campusroute::storage::open_mode;
using campusroute::storage::read_connections;
using campusroute::storage::read_floor_index;
using campusroute::storage::read_locations;
using campusroute::storage::Row;
using campusroute::storage::Statement;
using campusroute::storage::StorageError;
using campusroute::storage::storage_error_code;
using campusroute::storage::to_string;
using campusroute::storage::verify_schema;

[[nodiscard]] constexpr std::size_t operator""_z(unsigned long long value) noexcept {
    return static_cast<std::size_t>(value);
}

template <class T>
[[nodiscard]] T expect_ok(std::expected<T, StorageError> result,
                          std::source_location location = std::source_location::current()) {
    if (!result.has_value()) {
        ::testing::fail(std::format("storage error {}: {}", to_string(result.error().code), result.error().message),
                        location);
    }
    return std::move(*result);
}

void expect_ok(std::expected<void, StorageError> result,
               std::source_location location = std::source_location::current()) {
    if (!result.has_value()) {
        ::testing::fail(std::format("storage error {}: {}", to_string(result.error().code), result.error().message),
                        location);
    }
}

[[nodiscard]] std::string read_text_file(const std::filesystem::path& path) {
    std::ifstream stream{path, std::ios::binary};
    CHECK(stream.good());
    return std::string{std::istreambuf_iterator<char>{stream}, std::istreambuf_iterator<char>{}};
}

class temporary_database_file {
public:
    explicit temporary_database_file(std::string_view name) {
        static std::size_t counter = 0;
        path_ = std::filesystem::path{CAMPUSROUTE_TEST_TEMP_DIR} /
                std::format("campusroute-{}-{}.sqlite", name, ++counter);
        std::error_code ignored;
        std::filesystem::remove(path_, ignored);
    }

    ~temporary_database_file() {
        std::error_code ignored;
        std::filesystem::remove(path_, ignored);
    }

    temporary_database_file(const temporary_database_file&) = delete;
    temporary_database_file& operator=(const temporary_database_file&) = delete;

    [[nodiscard]] const std::filesystem::path& path() const noexcept { return path_; }

private:
    std::filesystem::path path_;
};

[[nodiscard]] Database create_database(const std::filesystem::path& path) {
    auto database = expect_ok(Database::open(path, open_mode::create));
    expect_ok(database.execute(read_text_file(std::filesystem::path{CAMPUSROUTE_SCHEMA_FILE})));
    return database;
}

void insert_source(Database& database) {
    auto statement = expect_ok(database.prepare(
        "INSERT INTO sources (id, title, url, notes) VALUES (?1, ?2, ?3, ?4)"));
    expect_ok(statement.bind(1, "test-source"));
    expect_ok(statement.bind(2, "Storage test source"));
    expect_ok(statement.bind(3, "https://example.test/source"));
    expect_ok(statement.bind(4, nullptr));
    CHECK(!expect_ok(statement.step()));
}

void insert_location(Database& database, std::string_view id, std::string_view building, std::string_view floor_label,
                     std::optional<double> x, std::optional<double> y, std::optional<double> elevation) {
    auto statement = expect_ok(database.prepare(
        "INSERT INTO locations (id, building, floor_label, x_m, y_m, elevation_m, source_id) "
        "VALUES (?1, ?2, ?3, ?4, ?5, ?6, ?7)"));
    expect_ok(statement.bind(1, id));
    expect_ok(statement.bind(2, building));
    expect_ok(statement.bind(3, floor_label));
    if (x.has_value()) {
        expect_ok(statement.bind(4, *x));
    } else {
        expect_ok(statement.bind(4, nullptr));
    }
    if (y.has_value()) {
        expect_ok(statement.bind(5, *y));
    } else {
        expect_ok(statement.bind(5, nullptr));
    }
    if (elevation.has_value()) {
        expect_ok(statement.bind(6, *elevation));
    } else {
        expect_ok(statement.bind(6, nullptr));
    }
    expect_ok(statement.bind(7, "test-source"));
    CHECK(!expect_ok(statement.step()));
}

void insert_connection(Database& database, std::string_view id, std::string_view from_id, std::string_view to_id,
                       std::string_view kind, std::optional<double> distance, std::optional<double> travel_time,
                       std::optional<bool> step_free, std::optional<double> sheltered_fraction,
                       std::string_view availability, std::string_view access_requirement,
                       std::string_view verification_status) {
    auto statement = expect_ok(database.prepare(
        "INSERT INTO connections (id, from_id, to_id, kind, distance_m, travel_time_s, step_free, "
        "sheltered_fraction, availability, access_requirement, source_id, verification_status, verified_at) "
        "VALUES (?1, ?2, ?3, ?4, ?5, ?6, ?7, ?8, ?9, ?10, ?11, ?12, ?13)"));
    expect_ok(statement.bind(1, id));
    expect_ok(statement.bind(2, from_id));
    expect_ok(statement.bind(3, to_id));
    expect_ok(statement.bind(4, kind));
    if (distance.has_value()) {
        expect_ok(statement.bind(5, *distance));
    } else {
        expect_ok(statement.bind(5, nullptr));
    }
    if (travel_time.has_value()) {
        expect_ok(statement.bind(6, *travel_time));
    } else {
        expect_ok(statement.bind(6, nullptr));
    }
    if (step_free.has_value()) {
        expect_ok(statement.bind(7, *step_free ? 1 : 0));
    } else {
        expect_ok(statement.bind(7, nullptr));
    }
    if (sheltered_fraction.has_value()) {
        expect_ok(statement.bind(8, *sheltered_fraction));
    } else {
        expect_ok(statement.bind(8, nullptr));
    }
    expect_ok(statement.bind(9, availability));
    if (access_requirement.empty()) {
        expect_ok(statement.bind(10, nullptr));
    } else {
        expect_ok(statement.bind(10, access_requirement));
    }
    expect_ok(statement.bind(11, "test-source"));
    expect_ok(statement.bind(12, verification_status));
    if (verification_status == "verified") {
        expect_ok(statement.bind(13, "2026-12-01"));
    } else {
        expect_ok(statement.bind(13, nullptr));
    }
    CHECK(!expect_ok(statement.step()));
}

void insert_floor(Database& database, std::string_view id, std::string_view building, std::string_view floor_label,
                  std::string_view map_mode, std::optional<std::int64_t> reference_page) {
    auto statement = expect_ok(database.prepare(
        "INSERT INTO floor_index (id, building, floor_label, map_mode, reference_page) VALUES (?1, ?2, ?3, ?4, ?5)"));
    expect_ok(statement.bind(1, id));
    expect_ok(statement.bind(2, building));
    expect_ok(statement.bind(3, floor_label));
    expect_ok(statement.bind(4, map_mode));
    if (reference_page.has_value()) {
        expect_ok(statement.bind(5, *reference_page));
    } else {
        expect_ok(statement.bind(5, nullptr));
    }
    CHECK(!expect_ok(statement.step()));
}

void insert_fixture(Database& database) {
    expect_ok(database.execute("BEGIN"));
    insert_source(database);

    insert_location(database, "A:1F", "A", "1F", 10.5, 20.0, std::nullopt);
    insert_location(database, "A:2F", "A", "2F", std::nullopt, std::nullopt, std::nullopt);
    insert_location(database, "B:1F", "B", "1F", std::nullopt, std::nullopt, 3.5);

    insert_floor(database, "A:1F", "A", "1F", "schematic", 4);
    insert_floor(database, "A:2F", "A", "2F", "floor_only", std::nullopt);
    insert_floor(database, "B:1F", "B", "1F", "floor_only", std::nullopt);

    expect_ok(database.execute(
        "INSERT INTO floor_maps (floor_id, source_id, view_width, view_height, geometry_json) "
        "VALUES ('A:1F', 'test-source', 100, 80, '[]')"));
    expect_ok(database.execute(
        "INSERT INTO map_points (floor_id, id, kind, label, map_x, map_y) VALUES "
        "('A:1F', 'p1', 'room', 'Room 101', 10.0, 20.0), "
        "('A:1F', 'p2', 'room', 'Room 102', 30.0, 40.0)"));

    insert_connection(database, "a-1f-to-2f-stairs", "A:1F", "A:2F", "stairs", 12.5, 20.0, false, std::nullopt,
                      "open", "", "verified");
    insert_connection(database, "a-2f-to-1f-stairs", "A:2F", "A:1F", "stairs", 12.5, 20.0, false, std::nullopt,
                      "open", "", "verified");
    insert_connection(database, "a-2f-to-b-1f-bridge", "A:2F", "B:1F", "passage", 30.0, 40.0, true, 0.8, "open", "",
                      "verified");
    insert_connection(database, "b-1f-to-a-2f-bridge", "B:1F", "A:2F", "passage", std::nullopt, std::nullopt,
                      std::nullopt, std::nullopt, "unknown", "staff only", "unverified");
    insert_connection(database, "a-1f-to-b-1f-elevator", "A:1F", "B:1F", "elevator", std::nullopt, 30.0, true, 1.0,
                      "closed", "", "verified");

    expect_ok(database.execute("COMMIT"));
}

}  // namespace

TEST(open_read_only_reports_missing_file) {
    temporary_database_file file{"missing-file"};
    const auto database = Database::open(file.path(), open_mode::read_only);
    CHECK(!database.has_value());
    CHECK(database.error().code == storage_error_code::open_failed);
    CHECK(!database.error().message.empty());
}

TEST(schema_script_creates_a_valid_storage_schema) {
    temporary_database_file file{"schema"};
    auto database = create_database(file.path());

    CHECK(database.is_open());
    CHECK(!database.path().empty());
    CHECK(!database.library_version().empty());
    expect_ok(verify_schema(database));
}

TEST(reads_locations_with_optional_coordinates) {
    temporary_database_file file{"locations"};
    auto database = create_database(file.path());
    insert_fixture(database);

    const auto locations = expect_ok(read_locations(database));
    CHECK_EQ(locations.size(), 3_z);

    const auto a1 = std::ranges::find_if(locations, [](const Location& location) { return location.id == "A:1F"; });
    CHECK(a1 != locations.end());
    CHECK(std::abs(a1->x_m.value_or(0.0) - 10.5) < 1e-12);
    CHECK(std::abs(a1->y_m.value_or(0.0) - 20.0) < 1e-12);
    CHECK(!a1->elevation_m.has_value());

    const auto b1 = std::ranges::find_if(locations, [](const Location& location) { return location.id == "B:1F"; });
    CHECK(b1 != locations.end());
    CHECK(!b1->x_m.has_value());
    CHECK(std::abs(b1->elevation_m.value_or(0.0) - 3.5) < 1e-12);
}

TEST(reads_connections_with_kind_accessibility_and_nulls) {
    temporary_database_file file{"connections"};
    auto database = create_database(file.path());
    insert_fixture(database);

    const auto connections = expect_ok(read_connections(database));
    CHECK_EQ(connections.size(), 5_z);

    const auto stairs = std::ranges::find_if(
        connections, [](const Connection& connection) { return connection.id == "a-1f-to-2f-stairs"; });
    CHECK(stairs != connections.end());
    CHECK(stairs->kind == ConnectionKind::stairs);
    CHECK(std::abs(stairs->distance_m.value_or(0.0) - 12.5) < 1e-12);
    CHECK(stairs->step_free.has_value());
    CHECK(!*stairs->step_free);
    CHECK(stairs->availability == Availability::open);

    const auto unknown = std::ranges::find_if(
        connections, [](const Connection& connection) { return connection.id == "b-1f-to-a-2f-bridge"; });
    CHECK(unknown != connections.end());
    CHECK(!unknown->step_free.has_value());
    CHECK(!unknown->distance_m.has_value());
    CHECK(!unknown->travel_time_s.has_value());
    CHECK(unknown->availability == Availability::unknown);
    CHECK_EQ(std::string_view{unknown->access_requirement}, std::string_view{"staff only"});
}

TEST(verified_open_scope_reads_only_the_view) {
    temporary_database_file file{"scope"};
    auto database = create_database(file.path());
    insert_fixture(database);

    const auto verified = expect_ok(read_connections(database, connection_scope::verified_open));
    CHECK_EQ(verified.size(), 3_z);
    CHECK(std::ranges::all_of(verified, [](const Connection& connection) {
        return connection.availability == Availability::open;
    }));
    CHECK(std::ranges::none_of(verified, [](const Connection& connection) {
        return connection.id == "b-1f-to-a-2f-bridge";
    }));
}

TEST(reads_floor_index_with_drawing_metadata) {
    temporary_database_file file{"floors"};
    auto database = create_database(file.path());
    insert_fixture(database);

    const auto floors = expect_ok(read_floor_index(database));
    CHECK_EQ(floors.size(), 3_z);

    const auto drawing = std::ranges::find_if(floors, [](const auto& floor) { return floor.id == "A:1F"; });
    CHECK(drawing != floors.end());
    CHECK(drawing->has_drawing);
    CHECK_EQ(drawing->map_point_count, 2);
    CHECK(drawing->reference_page.has_value());
    CHECK_EQ(drawing->reference_page.value_or(0), 4);

    const auto plain = std::ranges::find_if(floors, [](const auto& floor) { return floor.id == "A:2F"; });
    CHECK(plain != floors.end());
    CHECK(!plain->has_drawing);
    CHECK_EQ(plain->map_point_count, 0);
}

TEST(load_graph_builds_an_indexed_graph_from_sqlite) {
    temporary_database_file file{"graph"};
    auto database = create_database(file.path());
    insert_fixture(database);

    const auto graph = expect_ok(load_graph(database));
    CHECK_EQ(graph.location_count(), 3_z);
    CHECK_EQ(graph.connection_count(), 5_z);

    const auto stats = graph.stats();
    CHECK_EQ(stats.open_connections, 4_z);
    CHECK_EQ(stats.closed_connections, 1_z);
    CHECK_EQ(stats.unknown_availability, 0_z);
    CHECK_EQ(stats.step_free_connections, 2_z);
    CHECK_EQ(stats.unknown_step_free, 1_z);
    CHECK_EQ(stats.timed_connections, 4_z);
    CHECK_EQ(stats.vertical_connections, 5_z);
    CHECK_EQ(graph.nodes_on_floor("A", "1F").size(), 1_z);
    CHECK(graph.find_location("A:2F").has_value());
    CHECK(graph.find_connection("a-2f-to-b-1f-bridge").has_value());
    CHECK(graph.find_connection("b-1f-to-a-2f-bridge").has_value());
}

TEST(load_graph_verified_scope_excludes_unverified_edges) {
    temporary_database_file file{"graph-scope"};
    auto database = create_database(file.path());
    insert_fixture(database);

    const auto graph = expect_ok(load_graph(database, {.scope = connection_scope::verified_open}));
    CHECK_EQ(graph.location_count(), 3_z);
    CHECK_EQ(graph.connection_count(), 3_z);
    CHECK(!graph.find_connection("b-1f-to-a-2f-bridge").has_value());
}

TEST(statement_outlives_database_through_shared_state) {
    temporary_database_file file{"statement-lifetime"};
    std::optional<Statement> statement;
    {
        auto database = create_database(file.path());
        expect_ok(database.execute("CREATE TABLE sample (value TEXT)"));
        expect_ok(database.execute("INSERT INTO sample VALUES ('kept')"));
        statement.emplace(expect_ok(database.prepare("SELECT value FROM sample")));
    }

    CHECK(expect_ok(statement->step()));
    const Row row = statement->row();
    CHECK_EQ(row.text("value").value_or(""), std::string_view{"kept"});
}

TEST(prepared_statements_bind_and_read_typed_values) {
    temporary_database_file file{"bindings"};
    auto database = create_database(file.path());

    auto statement = expect_ok(
        database.prepare("SELECT ?1 AS text_value, ?2 AS int_value, ?3 AS real_value, ?4 AS null_value"));
    expect_ok(statement.bind(1, "hello"));
    expect_ok(statement.bind(2, 42));
    expect_ok(statement.bind(3, 2.5));
    expect_ok(statement.bind(4, nullptr));

    CHECK(expect_ok(statement.step()));
    const Row row = statement.row();
    CHECK_EQ(row.text("text_value").value_or(""), std::string_view{"hello"});
    CHECK_EQ(row.integer("int_value").value_or(0), 42);
    CHECK(std::abs(row.real("real_value").value_or(0.0) - 2.5) < 1e-12);
    CHECK(row.is_null("null_value"));
    CHECK(!row.text("null_value").has_value());
    CHECK(!expect_ok(statement.step()));

    expect_ok(statement.reset());
    expect_ok(statement.bind(1, std::string_view{"again"}));
    CHECK(expect_ok(statement.step()));
    CHECK_EQ(statement.row().text("text_value").value_or(""), std::string_view{"again"});

    bool threw = false;
    try {
        (void)row.column_index("absent");
    } catch (const std::logic_error&) {
        threw = true;
    }
    CHECK(threw);
}

TEST(missing_schema_is_reported_before_querying) {
    temporary_database_file file{"missing-schema"};
    auto database = expect_ok(Database::open(file.path(), open_mode::create));

    const auto schema = verify_schema(database);
    CHECK(!schema.has_value());
    CHECK(schema.error().code == storage_error_code::schema_missing);
    CHECK(schema.error().message.find("locations") != std::string::npos);

    const auto graph = load_graph(database);
    CHECK(!graph.has_value());
    CHECK(graph.error().code == storage_error_code::schema_missing);
}

TEST(generated_dataset_is_readable_when_present) {
#ifndef CAMPUSROUTE_TEST_DATABASE
    std::printf("  (skipped: CAMPUSROUTE_TEST_DATABASE was not configured)\n");
#else
    const std::filesystem::path path{CAMPUSROUTE_TEST_DATABASE};
    if (!std::filesystem::exists(path)) {
        std::printf("  (skipped: generated dataset database is absent)\n");
        return;
    }

    auto database = expect_ok(Database::open(path));
    expect_ok(verify_schema(database));

    const auto floors = expect_ok(read_floor_index(database));
    CHECK_EQ(floors.size(), 57_z);
    CHECK_EQ(static_cast<std::size_t>(
                 std::ranges::count_if(floors, [](const auto& floor) { return floor.has_drawing; })),
             37_z);

    const auto connections = expect_ok(read_connections(database));
    CHECK_EQ(connections.size(), 2204_z);
    CHECK_EQ(static_cast<std::size_t>(std::ranges::count_if(connections, [](const Connection& connection) {
                 return connection.step_free == true;
             })),
             2020_z);
    CHECK_EQ(static_cast<std::size_t>(std::ranges::count_if(connections, [](const Connection& connection) {
                 return connection.step_free == false;
             })),
             164_z);
    CHECK_EQ(static_cast<std::size_t>(std::ranges::count_if(connections, [](const Connection& connection) {
                 return !connection.step_free.has_value();
             })),
             20_z);
    CHECK_EQ(static_cast<std::size_t>(std::ranges::count_if(connections, [](const Connection& connection) {
                 return connection.sheltered_fraction.value_or(-1.0) == 1.0;
             })),
             2155_z);
    CHECK_EQ(static_cast<std::size_t>(std::ranges::count_if(connections, [](const Connection& connection) {
                 return connection.sheltered_fraction.value_or(-1.0) == 0.0;
             })),
             49_z);

    const auto elevator = std::ranges::find_if(
        connections, [](const Connection& connection) { return connection.id == "mudd-1f-4f-elevator"; });
    CHECK(elevator != connections.end());
    CHECK(elevator->kind == ConnectionKind::elevator);
    CHECK(elevator->step_free == true);
    CHECK(elevator->sheltered_fraction.value_or(-1.0) == 1.0);
    CHECK(std::abs(elevator->distance_m.value_or(0.0) - 13.0) < 1e-12);

    const auto outdoor = std::ranges::find_if(
        connections, [](const Connection& connection) { return connection.id == "cepsr-2f-to-campus-exit"; });
    CHECK(outdoor != connections.end());
    CHECK(outdoor->sheltered_fraction.value_or(-1.0) == 0.0);

    // `is_sheltered` is a generated column derived from sheltered_fraction.
    // Verify that the database itself agrees with the value the C++ mapper reads.
    auto integrity = expect_ok(database.prepare(
        "SELECT COUNT(*) AS mismatches FROM connections WHERE is_sheltered IS NOT "
        "(CASE WHEN sheltered_fraction = 1 THEN 1 WHEN sheltered_fraction = 0 THEN 0 END)"));
    CHECK(expect_ok(integrity.step()));
    CHECK_EQ(integrity.row().integer("mismatches").value_or(-1), 0);

    const auto graph = expect_ok(load_graph(database));
    CHECK_EQ(graph.location_count(), 724_z);
    CHECK_EQ(graph.connection_count(), 2204_z);
    CHECK_EQ(graph.stats().open_connections, 2204_z);
    CHECK_EQ(graph.stats().unknown_availability, 0_z);

    // The source rows stay unknown; only the imported graph normalizes them.
    const auto raw_graph = expect_ok(load_graph(database, {.treat_unknown_as_open = false}));
    CHECK_EQ(raw_graph.stats().open_connections, 0_z);
    CHECK_EQ(raw_graph.stats().unknown_availability, 2204_z);

    auto rooms = expect_ok(database.prepare(
        "SELECT COUNT(*) AS room_count FROM location_details AS d "
        "JOIN map_points AS p ON p.floor_id = d.floor_id AND p.id = d.map_point_id "
        "WHERE d.kind = 'room' AND p.kind = 'room_label'"));
    CHECK(expect_ok(rooms.step()));
    CHECK_EQ(rooms.row().integer("room_count").value_or(-1), 202);

    const auto verified = expect_ok(read_connections(database, connection_scope::verified_open));
    CHECK(verified.empty());
#endif
}
