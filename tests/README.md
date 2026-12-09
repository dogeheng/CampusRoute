# Tests

Four suites share `support/test_framework.hpp` and `test_main.cpp`:

- `graph_tests.cpp` covers graph construction and validation.
- `storage_tests.cpp` covers SQLite access and graph import.
- `routing_tests.cpp` covers Dijkstra, A*, cost policies, and route reconstruction.
- `server_tests.cpp` covers the JSON writers, `/api/map` and `/api/route`, closures, and elevator grouping.

The graph suite checks directed adjacency, multi-floor grouping, duplicate ids,
unknown endpoints, self-loops, malformed cost records, unknown availability and
step-free data, asymmetric and isolated connections, closed elevators through
policies, statistics, and copy/move value semantics.

The storage suite creates a temporary database from `db/schema.sql`, inserts a
small fixture, and checks location and connection mapping, NULL coordinates,
connection scopes, floor metadata, schema verification, prepared-statement
binding, statement lifetime after the owning `Database` is destroyed, and
`load_graph()`. When a generated Morningside database is available, an optional
integration test reads it and checks the current location, connection, floor and drawing
counts, room markers linked to their floors, and the generated `is_sheltered`
column. It also verifies the default unknown-to-open import
normalization and the raw-value option.

The routing suite covers known shortest paths, directed edges, same-node
routes, unknown nodes, closed-edge exclusion, step-free filtering of stairs and
unknown accessibility, restricted access, unknown availability, hard
weather-shelter filtering (including rejection of partial/unknown shelter),
combined step-free + weather constraints, kind-specific
walking/stair/elevator time estimates,
configurable speeds and elevator wait, A* matching Dijkstra with a zero
heuristic, custom heuristics, invalid options, distance-based cost fallback,
id-based routing, and multi-floor path exposure.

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

The routing suite uses synthetic records with explicit costs. The generated
Morningside dataset has estimated distances for most connections; the storage
import treats unknown availability as open by default and keeps explicit
`closed` edges closed. Fastest, weather-protected, and step-free routes therefore
use the walking, stair, and elevator estimates; step-free mode only uses edges explicitly marked step-free.
