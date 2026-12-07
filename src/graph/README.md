# Graph implementation

The directed, multi-level graph lives here. It is built from the domain records in
`include/campusroute/model.hpp` and is independent of SQLite and routing: storage
supplies `Location`/`Connection` values, and `src/routing` will consume node and edge ids.

## Layout

| File | Contents |
|---|---|
| `include/campusroute/graph/ids.hpp` | Strong `NodeId`/`EdgeId` handles over dense indexes. |
| `include/campusroute/graph/graph.hpp` | Immutable `Graph`, floor groups, statistics, filtered traversal views. |
| `include/campusroute/graph/builder.hpp` | `GraphBuilder` and `make_graph`, producing `std::expected<Graph, ValidationReport>`. |
| `include/campusroute/graph/validation.hpp` | Issue codes, severities, `ValidationReport`, `validate_records`, text rendering. |
| `include/campusroute/graph/policy.hpp` | Small `constexpr` connection predicates (`is_available`, `is_open`, `is_step_free`, ...). |
| `src/graph/graph.cpp` | CSR construction, id indexes, floor grouping, lookups, statistics. |
| `src/graph/validation.cpp` | Record validation and report formatting. |
| `src/graph/builder.cpp` | Build orchestration and the `make_graph` factory. |

## Build

```cpp
#include "campusroute/graph/builder.hpp"
#include "campusroute/graph/policy.hpp"

using namespace campusroute::graph;

GraphBuilder builder;
builder.add_locations(locations);       // any input_range of Location
builder.add_connections(connections);   // any input_range of Connection

std::expected<Graph, ValidationReport> built = builder.build();
if (!built) {
    std::cerr << format_report(built.error()) << '\n';
    return 1;
}

const Graph& graph = *built;
const NodeId start = *graph.find_location("CEPSR:9F");

// Traversable by default: only explicitly closed edges are excluded.
for (const EdgeId edge : graph.outgoing(start, policy::is_available)) {
    const NodeId next = graph.target(edge);
    // ...
}

for (const NodeId next : graph.neighbors_where(start, [](const Connection& connection) {
         return policy::is_available(connection) && policy::is_step_free(connection);
     })) {
    // ...
}
```

`GraphBuilder` records in any order, so connections may be added before the locations
they reference. `build()` validates first and returns the report instead of a graph when
any error exists; the builder stays usable afterwards. Duplicate ids, unknown endpoints,
self-loops, and impossible cost values are errors. Unknown metadata, one-directional
connections, and isolated locations are reported as warnings or information so that field
data can still be loaded and inspected.

## Model

- **Dense ids, one table per record type.** `NodeId` and `EdgeId` are distinct strong types,
  so a node id cannot be passed where an edge id is expected. The default-constructed value
  is invalid, not index zero.
- **Compressed adjacency.** Outgoing and incoming edge lists are built once into offsets
  (`out_offset_`/`in_offset_`) plus flat id arrays. `out_edges()` and `in_edges()` return
  `std::span<const EdgeId>` without allocating, in connection insertion order.
- **Directed only.** The data model records each direction separately. The validator warns
  when a connection has no reverse, which is exactly how the current field data looks (for
  example the CEPSR–Mudd skybridge has unknown reverse access).
- **Floors are building-local labels, never elevations.** Locations are grouped by
  `(building, floor_label)`; `"2F"` in CEPSR and `"2F"` in Pupin are unrelated groups.
  `crosses_level()` compares those pairs, not coordinates.
- **Availability defaults to usable.** Building a graph never drops an edge by
  availability; `closed` records are kept for reporting and policy checks.
  `policy::is_available` is the default rule (`availability != closed`, so
  unknown is usable), while `policy::is_open` is the stricter verified-open
  selection.
- **Unknown accessibility stays unknown.** `step_free` remains `std::optional<bool>`.
  `policy::is_step_free` accepts only a verified `true`, so a step-free route cannot
  silently use an unverified passage.
- **Value semantics.** Copying or moving a `Graph` is safe: no pointer or view is stored
  inside it. Spans and filtered views returned by a `Graph` refer to that graph and must
  not outlive it.
- **Index space.** Node and edge counts must stay below 2³² − 1; `Graph` throws
  `std::length_error` beyond that. That is far past any campus dataset.

## Validation codes

`validate_records()` returns a `ValidationReport`. Each `Issue` has a code, the offending
location/connection id, and a formatted message.

| Severity | Codes | Meaning |
|---|---|---|
| error | `empty_identifier`, `duplicate_location`, `duplicate_connection`, `unknown_endpoint`, `self_loop`, `missing_building`, `missing_floor_label`, `negative_distance`, `negative_travel_time`, `invalid_sheltered_fraction`, `step_free_contradiction` | The records cannot produce a trustworthy graph. |
| warning | `questionable_step_free`, `asymmetric_connection`, `isolated_location` | Usable, but a route policy may reject or misjudge the record until it is checked. |
| info | `unknown_availability`, `unknown_step_free`, `missing_cost`, `closed_connection` | Coverage notes for benchmarks and field work. |

`report.count(Severity::error)`, `report.issues_with(Severity::warning)`, and
`report.summary()` expose the findings. `format_report()` renders one line per issue for
the CLI.

## Modern C++ used

The library targets C++23 and uses the language/library features that make this model
small and safe:

- `std::expected<Graph, ValidationReport>` for build results, instead of output
  parameters and error flags.
- `std::span` for table access and adjacency, so traversal has no per-call allocation.
- `std::ranges` views (`views::filter`, `views::transform`, `views::iota`) for lazy,
  composable adjacency queries; `std::ranges` algorithms for sorting, lookup, and counting.
- Concepts (`edge_filter`, `std::predicate`, `input_range`) constraining the filtered
  traversal and batch-adding APIs.
- `std::to_underlying`, `std::array`, and `constexpr` tables for severities and issue
  names; `severity_of()` is a `constexpr` classification rather than a per-issue field.
- Designated initializers for `Issue`, `FloorGroup`, `EdgeEnds`, and `GraphStats`;
  `operator<=>`/defaulted `operator==` on the id handles.
- `[[nodiscard]]`, `noexcept`, heterogeneous sorted-id lookup, and `std::string_view`
  parameters throughout.

### Why headers and not C++20 modules

The project must build with every CMake generator it supports. CMake's module scanning is
only available for the Ninja and Visual Studio generators, so a module interface would
make the plain `cmake -S . -B build` flow fail on Makefile-based toolchains. The public
headers are written to be module-friendly (no macros, no global mutable state); a module
interface can be added once the build system requires Ninja.

## Tests

`tests/graph_tests.cpp` exercises the graph: directed adjacency, multi-floor grouping,
validation failures, unknown metadata, closed elevators, step-free conservatism, statistics,
and value semantics. Run them with CTest:

```sh
cmake -S . -B build
cmake --build build
ctest --test-dir build --output-on-failure
```

Visual Studio configurations need the configuration name:

```sh
ctest --test-dir build -C Debug --output-on-failure
```
