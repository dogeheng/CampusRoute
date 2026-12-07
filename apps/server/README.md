# campusroute_server

A local HTTP server that exposes the routing library as a JSON API and serves
the static web front end. It listens on `127.0.0.1` only.

## Running

Build the project and the dataset first (see the root `README.md`), then from
the repository root:

```sh
./build/campusroute_server --db data/processed/morningside-v1/campusroute.sqlite
# open http://127.0.0.1:8080/
```

On a Visual Studio build use `.\build\Debug\campusroute_server.exe`.

| Option | Default | Meaning |
|---|---|---|
| `--db <path>` | required | SQLite database built by `scripts/build_map_dataset.py`, opened read-only |
| `--port <port>` | `8080` | TCP port on `127.0.0.1` |
| `--web <dir>` | `apps/web` | directory served at `/` (relative paths resolve against the working directory) |

The database is read once at startup: every location and every connection
(`connection_scope::all`), the floor index, `location_details`, and
`directory_entries`. A missing file, a missing schema object, or an invalid
graph stops the server with a message and a non-zero exit code; so does a port
that is already in use.

## Code layout

| File | Contents |
|---|---|
| `main.cpp` | Argument parsing and cpp-httplib wiring. |
| `api.hpp`, `api.cpp` | Loading, the cached state, and the `/api/map` and `/api/route` handlers. No HTTP dependency, so `tests/server_tests.cpp` calls them directly. |
| `json.hpp`, `json.cpp` | A small JSON writer (string escaping, shortest round-trip numbers, `null` for non-finite values). |

## API

Every response is `Content-Type: application/json; charset=utf-8`. Fields that
are unknown in the data are `null`, never `0` or `""`; in particular
`step_free: null` means "not verified", which is different from `false`.

### `GET /api/map`

```json
{
  "locations":   [{"id", "label", "kind", "building", "floor_label"}],
  "connections": [{"id", "from", "to", "kind", "distance_m", "travel_time_s", "step_free",
                   "sheltered_fraction", "availability", "access_requirement"}],
  "floors":      [{"id", "building", "floor_label", "map_mode", "has_drawing"}],
  "directory":   [{"floor_id", "label", "room_on_sign", "target_building"}]
}
```

- `label` and `kind` come from `location_details` (`kind` is `floor`, `outdoor`,
  or `building_endpoint`); they are `null` for a location without a details row.
- Connection `kind` is one of `corridor`, `outdoor_path`, `ramp`, `stairs`,
  `elevator`, `passage`; `availability` is `unknown`, `open`, or `closed`.
- `directory` lists distinct `(floor_id, label, room_on_sign, target_building)`
  rows; the same sign seen in two sources appears once.

### `GET /api/route`

| Parameter | Required | Meaning |
|---|---|---|
| `from`, `to` | yes | location ids, for example `Mudd:4F` |
| `mode` | no | `fastest` (default), `step-free` / `step_free`, `weather-protected` / `weather` |
| `closed` | no | comma-separated connection ids to treat as closed for this request |

Closed connections are applied by rebuilding the graph for that request with
their `availability` set to `closed`; the cached data is not changed.

Success (HTTP 200):

```json
{
  "status": "ok",
  "from": "Mudd:4F", "to": "Pupin:6F", "mode": "fastest", "closed": [],
  "total_time_s": 111.8,
  "total_distance_m": 156.5,
  "cost": 111.8,
  "stats": {"expanded": 41, "frontier_peak": 8},
  "nodes": [{"id", "label", "kind", "building", "floor_label"}],
  "legs":  [{"connection_id", "from", "to", "kind", "time_s", "distance_m", "step_free",
             "sheltered_fraction", "availability", "crosses_level"}]
}
```

- `legs[i]` goes from `nodes[i]` to `nodes[i + 1]`.
- `time_s` and `total_time_s` are real walking time: `travel_time_s` when it is
  measured, otherwise `distance_m / 1.4 m/s` (the engine's fastest-mode rule).
- `cost` is the engine's `Route::cost`. In `weather-protected` mode it includes
  the shelter penalty and is a weight, not a time; show `total_time_s` to users.
- `total_distance_m` is `null` when any leg has no `distance_m`.
- `mode` and `closed` echo the request in canonical form (`weather` becomes
  `weather-protected`; repeated or empty `closed` items are dropped).

No route under the chosen mode and closures (HTTP 200):

```json
{"status": "no_route", "from": "...", "to": "...", "mode": "...", "closed": [], "message": "..."}
```

Errors:

| HTTP | `code` | When |
|---|---|---|
| 400 | `invalid_request` | `from` or `to` missing or empty, unknown `mode`, unknown id in `closed` |
| 404 | `unknown_node` | `from` or `to` is not a location id |
| 500 | `internal_error` | should not happen; reports an engine or graph failure |

Error bodies are `{"status": "error", "code": "...", "message": "..."}`.

### Static files

Any other path is served from the `--web` directory; `/` returns
`index.html`.
