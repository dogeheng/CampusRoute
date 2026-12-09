# campusroute_server

A local HTTP server that exposes the routing library as a JSON API and serves
the static web front end. It listens on `127.0.0.1` only.

## Running

On Windows, the repository includes a launcher that builds the server, rebuilds
the SQLite database and web geometry, starts the server, and opens the browser:

```powershell
.\scripts\run_web.cmd
# or: .\scripts\run_web.ps1 -Port 8090 -NoBrowser
```

The server stays in the same console; press `Ctrl+C` to stop it. The launcher
works from any checkout location.

For a manual run, build the project and the dataset first (see the root
`README.md`), then from the repository root:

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
| `closed_elevators` | no | comma-separated elevator landing ids; each closes its whole elevator |
| `cuid` | no | set to `1` when the traveler has CUID street-entry access. Other access restrictions still apply. |

An elevator is a group of locations joined by `elevator` connections in either
direction, computed once at startup and named by its smallest location id.
Giving any landing in `closed_elevators` closes every elevator connection of
that elevator, so a client never has to list hundreds of connection ids in the
URL. Both parameters can be combined. Closed connections are applied by
rebuilding the graph for that request with their `availability` set to
`closed`; the cached data is not changed.

Success (HTTP 200):

```json
{
  "status": "ok",
  "from": "Mudd:4F", "to": "Pupin:6F:room_601",
  "mode": "step-free,weather-protected", "modes": ["step-free", "weather-protected"],
  "closed": [], "closed_elevators": [],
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
  `closed` items are dropped. `closed` lists only the connection ids the
  request named; `closed_elevators` lists one name per closed elevator (its
  smallest landing id), not the connections it expands to.

No route under the chosen mode and closures (HTTP 200):

```json
{"status": "no_route", "from": "...", "to": "...", "mode": "...", "modes": [], "closed": [],
 "closed_elevators": [], "message": "..."}
```

Errors:

| HTTP | `code` | When |
|---|---|---|
| 400 | `invalid_request` | `from` or `to` missing or empty, unknown `mode`, unknown id in `closed`, an id in `closed_elevators` that is unknown or has no elevator connection |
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
| `js/search.js` | Place search (aliases, room numbers, floor phrases, typo tolerance; see below) and the ARIA combobox. |
| `js/steps.js` | Pure functions that merge legs into readable steps. |
| `js/panel.js` | Rendering of status messages, summary, closed list, and steps. |
| `js/closures.js` | Closure tokens: whole elevators and single connections, their labels, and expansion to connection ids. |
| `js/map/index.js` | The 2.5D map (entry point): SVG layers, zoom and pan, step highlighting in both directions, closure marks. |
| `js/map/projection.js` | Pure axonometric projection from the campus plane plus elevation to the screen. |
| `js/map/scene.js` | Pure functions that turn `geometry.json`, the map data and a route into projected shapes. |
| `js/map/view.js` | Zoom and pan arithmetic (fit to bounds, zoom about a point). |
| `js/format.js` | Time, distance, and floor name formatting. |
| `data/layout.json` | Hand-maintained map layout: building footprints, drawing orientation, node anchors, display constants. |
| `data/geometry.json` | Generated, not committed (see below). |

The page state lives in the URL hash, for example
`#from=Mudd%3A4F&to=Pupin%3A6F%3Aroom_601&step_free=1&covered=1&cuid=1&closed=a,b`,
so a reload or a shared link restores the route; `cuid=1` is the "I have a
Columbia ID" switch. With no hash the page starts empty: no route is requested, the
map shows the whole campus, and the panel offers "Show an example route" (Mudd
4F to Room 601). With only one end chosen, the panel asks for the other and the
map marks the chosen place.

Place search (`js/search.js`, pure functions apart from the combobox):

- Every query word must occur in an item's text (label, id, floor, building
  names and aliases such as Schapiro, NWC or Pupin Hall). This comes first.
- A word of 3–4 digits with an optional letter is a room number. Rooms and
  directory signs with that number rank first. CEPSR signs show only the last
  two digits, so "Room label 05 on sign" on 4F also answers to 405.
- A room number with no mapped room (1017) adds stand-ins after the real
  matches: up to three rooms on that floor with the nearest numbers, then the
  floor itself in each building (the number without its last two digits, so
  10F), limited to a building named in the query. Their second line says the
  room is not mapped.
- "10f", "10th floor", "floor 10", "level 10" and "10 floor" all mean 10F;
  NW's 10M mezzanine is found with "10m".
- A letters-only word that occurs nowhere is matched against the index words
  with a Damerau-Levenshtein allowance of 1 (4–7 letters) or 2 (8 or more);
  shorter words and digits are never corrected. Corrected matches rank last.
- Floors and rooms rank before directory entries; at most 8 results.
- An empty field lists every place by building when clicked or on ↓; focusing
  it alone does not open the list.

`closed` holds closure tokens. A plain token is one connection id; "Mark
closed" on a stair, passage or ramp step adds the step's connections and the
connections running the other way. A token starting with `@` is a whole
elevator, named by its smallest landing id (for example `@Pupin:10F:elevator`):
every elevator connection in the group of elevator connections that share
landings. The page sends plain tokens as `closed` and elevator tokens (without
the `@`) as `closed_elevators`; the server expands the elevators.

"Mark closed" appears only on elevator, stairs, passage and ramp steps.
Closures apply to the page's own requests only: they live in the URL hash and
are never written to the database, so a new page without them sees every
connection as the data has it.

A step gets the Outdoors tag, and its legs a dashed line on the map, when every
leg is outdoors (`isOutdoorLeg` in `js/steps.js`): both ends are outdoor
locations, or both ends are inside and the connection has `sheltered_fraction`
0 (an open-air walkway). A leg with one end outdoors and the other inside is a
door and never counts; an unknown `sheltered_fraction` does not count either.

### Map geometry

The map reads `apps/web/data/geometry.json`, which is generated from the
dataset and the layout file and is not committed. Once after checkout, and
again whenever `data/annotations/morningside-v1/dataset.json` or
`apps/web/data/layout.json` changes, run from the repository root:

```sh
python3 scripts/build_web_data.py
```

It needs Python 3.9 or later and no packages, and prints one line of counts
(how each location was placed, how many connections have a drawn polyline).
Without the file the page still plans routes and lists steps; the map area
says which command to run.

Positions are approximate. Building footprints in `layout.json` were
estimated from door and skybridge positions, not traced from an aerial image,
and each floor drawing is stretched onto its building's footprint. Locations
are placed, in order of preference, from their position on the floor drawing,
a named marker on the drawing, a per-building anchor, or the building center;
every landing of one elevator is then moved to a shared position so shafts
stay vertical.

The script also finds the entry floors: a floor with a `passage` to an outdoor
location opens onto the campus platform when that location is at or above
`display.campus_level_min_elevation_m` in `layout.json` (42 m), otherwise onto
West 120th Street. The map draws the campus platform faintly at its elevation,
fades the floors below it, and labels entry floors "4F, campus level" or
"1F, street level"; the step list does the same in its floor headings. When a
route walks outdoors (or starts or ends outdoors), the ground it walks on,
judged by the same elevation threshold, is drawn like a route floor in the
same blue: the campus platform, or an approximate 14 m band along West 120th
Street, at the average height of the route's outdoor points there. Entry
floors on that ground merge into the same surface, without a darker overlap.
