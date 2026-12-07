# Routing implementation

Routing sits directly on top of `campusroute_graph`. It never reads SQLite and
never parses records: it receives an already built `Graph` and answers one
question — what is the cheapest path from a start node to a goal node under a
travel policy?

## Layout

| File | Contents |
|---|---|
| `include/campusroute/routing/route.hpp` | `RouteOptions`, `Route`, `SearchStats`, `RoutingError`, `route_between()`, error formatting. |
| `include/campusroute/routing/cost.hpp` | `edge_cost()`, the policy-aware cost of one edge. |
| `include/campusroute/routing/search.hpp` | `dijkstra()`, `astar()`, the shared frontier search, `zero_heuristic`, and the `node_heuristic` concept. |
| `src/routing/cost.cpp` | Travel-mode filtering and cost model. |
| `src/routing/route.cpp` | Location-id convenience API and error formatting. |

Dijkstra and A* share one implementation. `dijkstra()` is simply A* with a zero
heuristic, so the two algorithms cannot drift apart.

## Usage

```cpp
#include "campusroute/routing/route.hpp"

auto route = campusroute::routing::route_between(
    graph, "CEPSR:4F", "Mudd:4F", {.mode = TravelMode::fastest});

if (!route) {
    std::cerr << campusroute::routing::format_error(route.error()) << '\n';
    return 1;
}

for (const auto node : route->path()) {
    // graph.location(node).id, graph.location(node).floor_label, ...
}
```

The lower-level API takes dense ids and is what the routing tests use:

```cpp
auto route = campusroute::routing::dijkstra(graph, start_node, goal_node);
auto route = campusroute::routing::astar(graph, start_node, goal_node, options, heuristic);
```

A custom heuristic receives `(node, goal)` and must be admissible and
consistent. The default `zero_heuristic` makes A* identical to Dijkstra, which
is the correct choice until the dataset has calibrated coordinates.

## Cost policy

`RouteOptions` selects the travel policy and the numeric knobs. `TravelMode` is
a bitmask: `fastest` is the zero/default mode, and constraints compose:

```cpp
const auto mode = TravelMode::step_free | TravelMode::weather_protected;
```

The search always minimizes travel time. A combined mode therefore means
"fastest path among edges that satisfy all requested hard constraints".

Distances are estimated per connection kind:

| Edge kind | Estimated time from `distance_m` |
|---|---|
| corridor, outdoor_path, ramp, passage | `distance_m / walking_speed_mps` (default 1.4 m/s) |
| stairs | `distance_m / stair_speed_mps` (default 0.5 m/s, distance is stair length) |
| elevator | `distance_m / elevator_speed_mps + elevator_wait_s` (defaults 1.0 m/s and 20 s; distance is the rise) |

A measured `travel_time_s` always wins over these estimates. An edge with
neither time nor distance has no cost and is skipped.

| Mode | Filtering | Cost |
|---|---|---|
| `fastest` (default, no constraint) | closed edges excluded; unknown availability allowed unless `require_open_availability` | measured time, else the kind-specific estimate above |
| `step_free` | closed edges excluded; `step_free == true` required; unknown availability allowed unless `require_open_availability` | same as fastest |
| `weather_protected` | closed edges excluded; only `sheltered_fraction == 1.0` is eligible | same estimate as fastest; no penalty |
| combinations | every selected hard filter must pass | same as fastest |

Across all modes:

- a closed connection is never used, even when its availability is otherwise
  unknown;
- a non-empty `access_requirement` blocks an edge unless
  `allow_restricted_access` is set;
- unknown step-free state never passes the step-free filter;
- weather-protected mode is a hard filter: unknown, unsafe, or partial shelter
  never passes; it is not a soft penalty;
- an edge with neither time nor distance has no cost and is skipped.

The current Morningside dataset has 145 candidate connections and no verified
open edges. 139 connections have an estimated `distance_m`; none has a measured
`travel_time_s`. `load_graph()` normalizes source `unknown` availability to
`open` by default (the school-closure convention), so the imported graph treats
all 145 edges as open; `load_options{.treat_unknown_as_open = false}` preserves
the raw values. Fastest, weather-protected, and step-free routes use the
kind-specific estimates. Step-free routing accepts the 88 connections marked
step-free true and excludes the 30 with unknown step-free state. `verified-open`
remains an opt-in strict scope with no rows until availability is verified.

## Result

`Route` contains the node path, the edge path, the total cost in seconds, and
search statistics. `path()` and `steps()` return `std::span` views over the
owned vectors:

```cpp
struct Route {
    std::vector<graph::NodeId> nodes;
    std::vector<graph::EdgeId> edges;
    double cost{};
    SearchStats stats{};  // expanded nodes, peak frontier size
};
```

Failures are `std::expected<Route, RoutingError>` values with an error code:
`unknown_node`, `no_path`, or `invalid_options`. `route_between()` replaces
dense node indexes with the location ids the caller supplied when it reports a
failure.

## Complexity

The search is Dijkstra/A* on the graph's CSR adjacency. Each edge is examined
when its source node is settled; the priority queue costs O((N + E) log N) time
and O(N) memory for distances and predecessors. `expanded` and `frontier_peak`
expose the work done, which is what the benchmark milestone will compare.

## Tests

`tests/routing_tests.cpp` covers known shortest paths, directed edges, closed
edges, same-node routes, unknown nodes, step-free filtering of stairs and
unknown accessibility, restricted access, unknown availability, hard weather
shelter filtering, combined step-free + weather constraints, A* matching
Dijkstra, custom heuristics, invalid options, distance
fallback, id-based routing, and multi-floor path exposure.

```sh
cmake -S . -B build
cmake --build build
ctest --test-dir build --output-on-failure
```
