# CampusRoute

Indoor and campus navigation for Columbia's Morningside campus. The current dataset covers Northwest Corner, Pupin, CEPSR, and Mudd. It contains floor drawings, directory entries, and connections collected from posted maps and field notes. The C++ executable is still a scaffold.

## Run locally

```sh
cmake -S . -B build
cmake --build build
./build/campusroute
```

Build the map data with Python 3.9 or newer.

```sh
python3 scripts/build_map_dataset.py
```

Open `data/processed/morningside-v1/index.html` after the build. The same command writes `campusroute.sqlite` and the SVGs there.

## Where to work

| File | Use |
|---|---|
| [Dataset](data/annotations/morningside-v1/dataset.json) | Edit floor drawings, destinations, and connection records here. |
| [SQLite schema](db/schema.sql) | Table and field definitions for the application. |
| [Build script](scripts/build_map_dataset.py) | Rebuild the database, SVGs, and floor map index. |
| [Data guide](docs/data.md) | Read this before working on the UI, routing, or field data. |

See the [project proposal](docs/proposal/CampusRoute_proposal.pdf) for the original scope.
