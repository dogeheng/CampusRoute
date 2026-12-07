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
    graph, "CEPSR:1F", "outdoors:cepsr-gate", {.mode = TravelMode::fastest});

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

`RouteOptions` selects the travel mode and the numeric knobs:

| Mode | Filtering | Cost |
|---|---|---|
| `fastest` | closed edges excluded; unknown availability allowed unless `require_open_availability` | measured `travel_time_s`, else `distance_m / walking_speed_mps`; neither means unusable |
| `step_free` | closed and non-open edges excluded; `step_free == true` required | same as fastest |
| `weather_protected` | same filtering as fastest | fastest cost multiplied by `1 + unsheltered_penalty * (1 - sheltered_fraction)`; unknown shelter counts as 0 |

Across all modes:

- a closed connection is never used;
- a non-empty `access_requirement` blocks an edge unless
  `allow_restricted_access` is set;
- unknown step-free state never passes the step-free filter;
- an edge with neither time nor distance has no cost and is skipped.

The current dataset has 13 candidate connections and no measured distance or
time, so a route query over the real database currently returns `no_path`. That
is a data-coverage result, not an algorithm failure: the tests use synthetic
records with measured costs.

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
unknown accessibility, restricted access, unknown availability, the weather
penalty, A* matching Dijkstra, custom heuristics, invalid options, distance
fallback, id-based routing, and multi-floor path exposure.

```sh
cmake -S . -B build
cmake --build build
ctest --test-dir build --output-on-failure
```
