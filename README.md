# CampusRoute

Multi-level navigation for Columbia University's Morningside campus.

The planned application supports fastest, step-free, and weather-protected routes across outdoor paths, building floors, elevators, stairs, ramps, and interbuilding passages. The first area of work is Mudd, CEPSR, Pupin, and nearby campus paths.

## Current status

This is the initial project scaffold. The C++20 executable builds and prints the project version. Initial domain records, a proposed SQLite schema, the project proposal, and a campus resource catalog are included. Routing algorithms, SQLite integration, a verified campus graph, and the route interface are not implemented yet.

## Build

Requirements: a C++20 compiler and CMake 3.20 or newer.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Debug
cmake --build build
./build/campusroute
```

Python 3.9 or newer is needed only for the resource verification helper. SQLite integration is planned; no SQLite dependency is required to compile this scaffold.

## Project layout

```text
apps/cli/                 Command-line entry point
include/campusroute/      Public C++ headers and domain records
src/graph/               Graph implementation
src/routing/             Dijkstra, A*, and routing costs
src/storage/             SQLite integration
tests/                   Correctness and integration tests
benchmarks/              Performance evaluation
config/                  Application defaults
db/schema.sql            Proposed SQLite schema
data/sources/            Versioned resource catalog and bundle metadata
data/raw/                Local original maps and drawings (ignored)
data/annotations/        Reviewed route annotations
data/processed/          Generated databases and exports (ignored)
data/samples/            Small reproducible graph fixtures
docs/proposal/           Original project proposal
docs/                    Architecture, roadmap, and data notes
scripts/                 Resource verification helper
```

## Maps and drawings

The catalog currently contains 249 records, including source pages and archive references, with 192 original PDF/image downloads and two extracted CEPSR map images. Browse [the catalog](data/sources/catalog.html), use [the JSON index](data/sources/manifest.json), or follow [the resource restoration instructions](docs/resources.md).

Large reference documents are distributed through the private `resources-2026-11-06` release rather than stored in Git history. Restoring that bundle enables the catalog's local file links.

## Design notes

- Model each connection as a directed edge.
- Preserve each building's own floor labels and explicit elevation transitions.
- Record provenance, access restrictions, verification dates, and uncertainty.
- Use verified accessible passages for step-free routing.
- Treat published drawings and historical maps as references requiring current route verification.

See [the proposal](docs/proposal/CampusRoute_proposal.pdf), [architecture outline](docs/architecture.md), and [roadmap](docs/roadmap.md).
