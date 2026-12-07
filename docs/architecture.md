# Architecture outline

The planned system has four layers:

1. A directed multi-level graph, using building-specific floor labels and explicit vertical transitions.
2. A C++20 routing library with Dijkstra, A*, and configurable costs for fastest, step-free, and weather-protected routes.
3. SQLite storage for locations, connections, sources, and verification state.
4. A CLI first, followed by a simple multi-floor route interface.

The initial scope is Mudd, CEPSR, Pupin, Northwest Corner, and nearby public campus paths. Floor numbers must not be treated as absolute elevations. Unknown accessibility and availability remain explicit; the step-free policy should use verified accessible connections.

The graph layer is implemented in `src/graph`: a C++23 builder with validation, dense node and edge ids, compressed adjacency, and building-local floor grouping. The SQLite storage adapter is implemented in `src/storage`: a read-only `Database`/`Statement`/`Row` API over the vendored SQLite amalgamation, schema verification, connection-scope selection, and `load_graph()` import. Routing is implemented in `src/routing`: a policy-aware cost model plus one shared frontier search that provides Dijkstra and A*, with route reconstruction and search statistics. The map builder already exports floor drawings and SQLite. The multi-floor route interface is still to be implemented. See the [data guide](data.md) for the current table layout and the [graph guide](../src/graph/README.md), [storage guide](../src/storage/README.md), and [routing guide](../src/routing/README.md) for the APIs.
