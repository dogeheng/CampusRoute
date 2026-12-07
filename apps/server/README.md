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
  "locations":   [{"id", "label", "kind", "building", "floor_label", "floor_id", "map_point_id",
                   "elevation_m"}],
  "connections": [{"id", "from", "to", "kind", "distance_m", "travel_time_s", "step_free",
                   "sheltered_fraction", "availability", "access_requirement"}],
  "floors":      [{"id", "building", "floor_label", "map_mode", "has_drawing"}],
  "directory":   [{"floor_id", "label", "room_on_sign", "target_building"}]
}
```

- `label`, `kind`, `floor_id` and `map_point_id` come from `location_details`;
  all four are `null` for a location without a details row. `kind` is `room`,
  `floor`, `outdoor`, or `building_endpoint` (corridor waypoints, landings,
  bridge approaches). `floor_id` names the `floors` entry and `map_point_id`
  the point on that floor's drawing; either can be `null`.
- `elevation_m` comes from `locations` (meters, NAVD88) and is `null` when
  unknown.
- Connection `availability` is the raw database value. The engine treats
  `unknown` as usable; only `closed` blocks an edge.
- Connection `kind` is one of `corridor`, `outdoor_path`, `ramp`, `stairs`,
  `elevator`, `passage`; `availability` is `unknown`, `open`, or `closed`.
- `directory` lists distinct `(floor_id, label, room_on_sign, target_building)`
  rows; the same sign seen in two sources appears once.

### `GET /api/route`

| Parameter | Required | Meaning |
|---|---|---|
| `from`, `to` | yes | location ids, for example `Mudd:4F` |
| `mode` | no | `fastest` (default), or a comma-separated combination of `step-free` / `step_free` and `weather-protected` / `weather` (same spellings as the CLI's `--mode`; an empty item is an error) |
| `closed` | no | comma-separated connection ids to treat as closed for this request |

Closed connections are applied by rebuilding the graph for that request with
their `availability` set to `closed`; the cached data is not changed.

Success (HTTP 200):

```json
{
  "status": "ok",
  "from": "Mudd:4F", "to": "Pupin:6F:room_601",
  "mode": "step-free,weather-protected", "modes": ["step-free", "weather-protected"],
  "closed": [],
  "total_time_s": 207.5,
  "total_distance_m": 218,
  "cost": 207.5,
  "stats": {"expanded": 506, "frontier_peak": 35},
  "nodes": [{"id", "label", "kind", "building", "floor_label", "floor_id", "map_point_id",
             "elevation_m"}],
  "legs":  [{"connection_id", "from", "to", "kind", "time_s", "distance_m", "step_free",
             "sheltered_fraction", "availability", "crosses_level"}]
}
```

- `legs[i]` goes from `nodes[i]` to `nodes[i + 1]`.
- Modes are hard filters and compose: `step-free` keeps only connections marked
  step-free, `weather-protected` only fully sheltered ones
  (`sheltered_fraction` 1). The search always minimizes travel time among the
  remaining connections.
- `time_s` comes from the engine's `edge_cost`: measured `travel_time_s` when
  present, otherwise an estimate from `distance_m` by connection kind (walking
  speed, stair speed, or elevator rise plus a wait). `total_time_s` is their
  sum and equals `cost`, the engine's `Route::cost`.
- `total_distance_m` is `null` when any leg has no `distance_m`. For stairs
  `distance_m` is the stair length and for elevators the vertical rise.
- `mode`, `modes` and `closed` echo the request in canonical form: `mode` is
  `fastest` or the constraint names joined with a comma in a fixed order,
  `modes` lists the same names (empty for fastest), and repeated or empty
  `closed` items are dropped.

No route under the chosen mode and closures (HTTP 200):

```json
{"status": "no_route", "from": "...", "to": "...", "mode": "...", "modes": [], "closed": [], "message": "..."}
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
`index.html`. Static responses carry `Cache-Control: no-cache`, so browsers
revalidate them (by ETag) and never run a stale module after an edit.

## Web front end

`apps/web/` is plain HTML, CSS and ES modules with no build step, served by
this program. It works offline: the Overpass font is bundled under
`apps/web/fonts/` (SIL Open Font License, `OFL.txt`).

| File | Contents |
|---|---|
| `index.html` | Page structure: the 360px control panel and the map area. |
| `css/app.css` | Colors, type scale, layout, focus styles, reduced motion. |
| `js/main.js` | Startup, URL hash sync, route requests (stale responses are dropped), actions. |
| `js/state.js` | The central store (`getState`, `setState`, `subscribe`) and hash encoding. |
| `js/api.js` | `/api/map` and `/api/route` client with normalized errors. |
| `js/search.js` | Place search index and the ARIA combobox. |
| `js/steps.js` | Pure functions that merge legs into readable steps. |
| `js/panel.js` | Rendering of status messages, summary, closed list, and steps. |
| `js/map.js` | Map area placeholder; it subscribes to the store for the coming map. |
| `js/format.js` | Time, distance, and floor name formatting. |

The page state lives in the URL hash, for example
`#from=Mudd%3A4F&to=Pupin%3A6F%3Aroom_601&step_free=1&covered=1&closed=a,b`,
so a reload or a shared link restores the route. With no hash the page opens
on that Mudd 4F to Room 601 example.
