# Storage implementation

The storage layer reads a SQLite database built by `scripts/build_map_dataset.py`
and turns its rows into the domain records the graph layer consumes. It is
read-only by design: the Python builder owns schema creation and writes, while
the C++ application opens the database with `SQLITE_OPEN_READONLY` and never
modifies the data.

## Layout

| File | Contents |
|---|---|
| `include/campusroute/storage/error.hpp` | `storage_error_code`, `StorageError`, one-line formatting. |
| `include/campusroute/storage/sqlite.hpp` | `Database`, `Statement`, `Row`; RAII SQLite handles and typed column access. |
| `include/campusroute/storage/dataset.hpp` | `connection_scope`, `load_options`, `read_locations`, `read_connections`, `read_floor_index`, `verify_schema`, `load_graph`. |
| `src/storage/sqlite.cpp` | Prepared statements, binding, row access, error mapping. |
| `src/storage/dataset.cpp` | SQL queries, row-to-record mapping, schema verification, graph import. |
| `src/storage/error.cpp` | Error rendering. |
| `third_party/sqlite/` | Unmodified SQLite 3.54.1 amalgamation (public domain). |

SQLite is vendored as its official amalgamation and compiled into a private
static library, so the project needs no system SQLite package, no DLL lookup,
and no platform-specific loader.

## Usage

```cpp
#include "campusroute/storage/dataset.hpp"

auto database = campusroute::storage::Database::open(
    "data/processed/morningside-v1/campusroute.sqlite");
if (!database) {
    std::cerr << campusroute::storage::format_error(database.error()) << '\n';
    return 1;
}

auto graph = campusroute::storage::load_graph(*database);  // or {.scope = connection_scope::verified_open}
if (!graph) {
    std::cerr << campusroute::storage::format_error(graph.error()) << '\n';
    return 1;
}

std::cout << graph->stats().locations << " locations, "
          << graph->stats().connections << " connections\n";
```

The CLI exposes the same path:

```sh
campusroute --db data/processed/morningside-v1/campusroute.sqlite
campusroute --db data/processed/morningside-v1/campusroute.sqlite --verified-open --floors
```

## Connection scope

`connections` contains every candidate edge, including unknown and closed
records. The `verified_open_connections` view in `db/schema.sql` contains only
rows with `availability = 'open'` and `verification_status = 'verified'`.
`read_connections()` and `load_graph()` therefore take a `connection_scope`:

- `connection_scope::all` — all candidate connections; useful for analysis,
  validation, and field-work reporting.
- `connection_scope::verified_open` — only the verified open view; the correct
  input for a route query that must not use unverified evidence.

`load_graph()` also normalizes source `unknown` availability to `open` by
default, because the school treats an unannounced connection as passable; only
an explicit `closed` record remains closed. Set
`load_options{.treat_unknown_as_open = false}` when the raw unknown values are
needed for analysis. The current dataset has 145 candidate connections and zero
verified open edges, so the verified scope currently produces a graph with no
connections. That is the intended, conservative result rather than a bug.

## Schema contract

`verify_schema()` checks the objects used by the graph and floor queries before
any row is read: `sources`, `locations`, `connections`, `location_details`,
`floor_index`, `floor_maps`, `map_points`, `directory_entries`, and
`verified_open_connections`. `load_graph()` calls it first, so a partially built
or unrelated SQLite file fails with `schema_missing` and a list of missing
objects instead of an opaque SQL error.

## Error model

Every fallible storage operation returns `std::expected<T, StorageError>`.
`StorageError` carries a stable `storage_error_code`, the extended SQLite result
code when the failure came from SQLite, and a formatted message. The codes are
`open_failed`, `prepare_failed`, `step_failed`, `execute_failed`,
`schema_missing`, `invalid_value`, and `graph_invalid` (graph validation failed;
the message contains the graph's formatted validation report).

SQL NULL is represented as `std::nullopt`, so the difference between an unknown
measurement and a measured zero survives the import. Required columns that are
unexpectedly NULL produce `invalid_value`.

## Lifetime

`Database` is move-only and owns a shared connection state. `Statement` keeps
that state alive, so a prepared statement remains usable after the `Database`
object that created it goes out of scope. `Statement` finalizes itself on
destruction; `Row` borrows the statement's current row and must be consumed
before the next `step()` or `reset()`.

## Tests

`tests/storage_tests.cpp` creates a temporary database from `db/schema.sql`,
inserts a small fixture, and checks row mapping, NULL handling, scope filtering,
schema errors, binding, statement lifetime, and `load_graph()`. An optional
integration test reads the generated Morningside database when CMake finds it
(the repository's `data/processed/morningside-v1/campusroute.sqlite` by default)
and checks the 94 locations, 145 connections, 51 floors, 36 drawings, step-free
and shelter counts, and the generated `is_sheltered` consistency.

```sh
cmake -S . -B build
cmake --build build
ctest --test-dir build --output-on-failure
```
