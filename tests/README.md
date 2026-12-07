# Tests

Three suites share `support/test_framework.hpp` and `test_main.cpp`:

- `graph_tests.cpp` covers graph construction and validation.
- `storage_tests.cpp` covers SQLite access and graph import.
- `routing_tests.cpp` covers Dijkstra, A*, cost policies, and route reconstruction.

The graph suite checks directed adjacency, multi-floor grouping, duplicate ids,
unknown endpoints, self-loops, malformed cost records, unknown availability and
step-free data, asymmetric and isolated connections, closed elevators through
policies, statistics, and copy/move value semantics.

The storage suite creates a temporary database from `db/schema.sql`, inserts a
small fixture, and checks location and connection mapping, NULL coordinates,
connection scopes, floor metadata, schema verification, prepared-statement
binding, statement lifetime after the owning `Database` is destroyed, and
`load_graph()`. When a generated Morningside database is available, an optional
integration test reads it and checks the 58 locations, 13 connections, 50 floor
records, and 36 drawings.

The routing suite covers known shortest paths, directed edges, same-node
routes, unknown nodes, closed-edge exclusion, step-free filtering of stairs and
unknown accessibility, restricted access, unknown availability, weather
shelter penalties, A* matching Dijkstra with a zero heuristic, custom
heuristics, invalid options, distance-based cost fallback, id-based routing,
and multi-floor path exposure.

Run everything through CTest:

```sh
cmake -S . -B build
cmake --build build
ctest --test-dir build --output-on-failure
```

For a Visual Studio configuration:

```sh
ctest --test-dir build -C Debug --output-on-failure
```

The executables can also be run directly; each prints one line per test and
exits non-zero on failure.

The routing suite uses synthetic records with measured times and distances;
the generated Morningside dataset has no measured connection costs yet, so a
route over the real database currently returns `no_path`.
