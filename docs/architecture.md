# Architecture outline

The planned system has four layers:

1. A directed multi-level graph, using building-specific floor labels and explicit vertical transitions.
2. A C++20 routing library with Dijkstra, A*, and configurable costs for fastest, step-free, and weather-protected routes.
3. SQLite storage for locations, connections, sources, and verification state.
4. A CLI first, followed by a simple multi-floor route interface.

The initial scope is Mudd, CEPSR, Pupin, Northwest Corner, and nearby public campus paths. Floor numbers must not be treated as absolute elevations. Unknown accessibility and availability remain explicit; the step-free policy should use verified accessible connections.

The C++ executable is a scaffold. The map builder already exports floor drawings and SQLite. The C++ storage adapter, pathfinding, and route interface are still to be implemented. See the [data guide](data.md) for the current table layout.
