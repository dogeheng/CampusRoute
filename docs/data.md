# Map and routing data

Edit [dataset.json](../data/annotations/morningside-v1/dataset.json) and run `python3 scripts/build_map_dataset.py` from the project root. The build uses [db/schema.sql](../db/schema.sql) and writes SQLite, the floor map index, and SVGs under `data/processed/morningside-v1/`. The application should open SQLite for reading. Regenerate it after an edit to the JSON.

The dataset has 57 floor records and 37 schematic drawings. Northwest Corner has 20 drawings, including a provisional 11M drawing. Pupin has drawings for floors 1–14. CEPSR has drawings for 4F, 7F, and 9F. The 7F drawing covers the elevator area only. Pupin and these CEPSR drawings provide approximate approaches to labeled rooms. NW and Mudd use floor landings. The Computer Science Building connection has an unknown destination floor. The pilot dataset adds street routes, stair and elevator links, and shelter tags.

## JSON format

Keep `version` at `1` for this format. IDs are case-sensitive. A floor ID follows `Building:Label`, for example `CEPSR:9F` or `NW:11M`. Floor labels are strings and refer to the named building.

| Array | Fields |
|---|---|
| `sources` | `id`, `title`, `uri`, `local_file`, `notes`, and optional `sha256`. Paths are relative to the repository root. |
| `floors` | `id`, `building`, `label`, `map_mode`, and `source_ids`. A schematic has a `map` object. Source page and labeling notes are optional. |
| `locations` | `id`, `label`, `kind`, `building`, `floor_label`, and `source_id`. Add `x_m`, `y_m`, and `elevation_m` only when measured or calibrated. |
| `connections` | `id`, `from_id`, `to_id`, `kind`, `availability`, `direction_status`, `evidence`, and `source_ids`. Use the fields below for costs, access, and verification. |
| `directory_entries` | `floor_id`, `label`, `room_on_sign`, `target_building`, `access_note`, and `source_id`. Search by sign text and use the returned floor ID. |
| `layout_references` | `building`, `example_floor`, `excluded_floor`, `bridge_floor`, `source_id`, and `note`. Mudd's typical-floor sketch is recorded here. |

A floor's `map_mode` is `schematic`, `floor_only`, or `image_reference`. In the `map` object, `width` and `height` define a floor-local drawing area with its origin at the upper left. `geometry` holds `{kind, points}` records, with `points` as a list of `[x, y]` pairs. The kinds are `outline`, `space`, and `corridor_alignment`. Each item in `map.points` has `id`, `kind`, `label`, `x`, and `y`. These coordinates locate marks within the drawing. They cannot be compared across floors or used to infer distance.

Use `floor`, `outdoor`, `building_endpoint`, or `room` for `locations.kind`. A floor location shares its ID with the matching floor record. A room points to its drawing through `floor_id` and `map_point_id`. Its routing endpoint is a hallway-side approach. Unknown floor labels are `null` in JSON and `unknown` in SQLite. Outdoor locations use `Outdoors` as the SQLite building value.

## Read the database

| Task | Tables |
|---|---|
| List floors, load the selected drawing | `floor_index`, left joined to `floor_maps` on `floor_id = id`. A floor-only destination can have no drawing. |
| Draw labels and symbols | `map_points`, filtered by `floor_id`. Its key is `(floor_id, id)`. |
| Review the drawn corridor network | `schematic_vertices` and `schematic_segments`. Both are indexed by floor. Crossing lines connect only at matching vertices. |
| Search a destination | Use `location_details` for mapped rooms and their floor. Use `directory_entries` for destinations that resolve to a floor. |
| Build the routing graph | `locations`, `location_details`, and `verified_open_connections`. Join details on `location_id = locations.id`. |
| Review evidence | `floor_sources`, `connection_sources`, `connection_notes`, and `sources`. |

```sql
SELECT f.id, f.floor_label, f.map_mode,
       m.view_width, m.view_height, m.geometry_json
FROM floor_index AS f
LEFT JOIN floor_maps AS m ON m.floor_id = f.id
WHERE f.id = :floor_id;
```

For example, bind `CEPSR:4F` to load a drawing or `Mudd:10F` to load a floor-only destination. Read its map markers with `SELECT id, kind, label, map_x, map_y FROM map_points WHERE floor_id = :floor_id`.

## Add a connection

Use existing location IDs for `from_id` and `to_id`. Record each direction separately. The CEPSR–Mudd skybridge is a good example because the two ends have different floor labels.

```json
{
  "id": "cepsr-9f-to-mudd-10f",
  "from_id": "CEPSR:9F",
  "to_id": "Mudd:10F",
  "kind": "passage",
  "availability": "unknown",
  "direction_status": "reported_direction",
  "step_free": null,
  "distance_m": null,
  "travel_time_s": null,
  "access_requirement": null,
  "evidence": "field_report",
  "source_ids": ["route-field-03", "E01", "E02"]
}
```

| Field | What to enter |
|---|---|
| `kind` | `corridor`, `outdoor_path`, `ramp`, `stairs`, `elevator`, or `passage`. |
| `availability` | `unknown`, `open`, or `closed`. |
| `step_free` | `true`, `false`, or `null` in JSON. SQLite stores `1`, `0`, or `NULL`. |
| `distance_m`, `travel_time_s` | Meters and seconds. Use `null` when unmeasured. For stairs, `distance_m` is the stair length; for elevators, it is the vertical rise. |
| `sheltered_fraction` | A value between 0 and 1, or `null` when unknown. |
| `is_sheltered` | Optional boolean shelter tag; SQLite exposes a generated `is_sheltered` column derived from a 0/1 `sheltered_fraction`. |
| `access_requirement` | Free-text access notes or `null`. Permission checks need an application rule. |
| `verification_status`, `verified_at` | Status defaults to `unverified`. Set `verified` and add a date after checking the edge. |
| `source_ids` | At least one observation or reference. The first entry becomes the primary source. |

In C++, index locations by ID and group edges by `from_id`. `verified_open_connections` contains only verified, open records. Availability is open by default; only an explicit `closed` record blocks an edge. For fastest routes, use a measured `travel_time_s` when present; otherwise estimate time from `distance_m`: walking speed for corridors and outdoor paths, a stair speed for stair length, and an elevator speed plus a wait allowance for elevator rise. For step-free routes, require `step_free = 1` and a non-closed connection, and apply any access restrictions. Weather-protected routing is a hard filter: only fully sheltered connections (`sheltered_fraction = 1`) are eligible, with the same time estimate as fastest. Step-free and weather-protected are composable constraints; the search still minimizes travel time among edges that satisfy all requested constraints. Use a zero A* heuristic until calibrated coordinates or another admissible estimate are available.

The routing layer in [src/routing](../src/routing/README.md) implements those policies: `RouteOptions` selects the mode and the walking, stair, and elevator parameters, `edge_cost()` filters closed, restricted, and non-step-free edges, and `dijkstra()`/`astar()` share one search. The current database has estimated distances for its routing edges and no measured travel times; fastest, weather-protected, and step-free routes use the estimates. `load_graph()` normalizes source `unknown` availability to `open` by default (the school-closure convention),; pass `load_options{.treat_unknown_as_open = false}` to preserve the raw values. The step-free filter requires an explicit true tag. `verified-open` is a separate strict scope and is empty until availability is verified.

The graph layer in [src/graph](../src/graph/README.md) already performs that indexing: `make_graph()` validates the records, `NodeId`/`EdgeId` replace string keys during traversal, and `policy::is_available` / `policy::is_step_free` express the default usable and step-free filters; `policy::is_open` is the stricter verified-open predicate. The [storage adapter](../src/storage/README.md) performs the SQLite half: `load_graph()` reads `locations` and `connections`, or the `verified_open_connections` view when the caller asks for verified open edges, and hands the records to the graph builder.

The database has candidate connections and zero verified open edges. Elevator banks include direct rides between their modeled stops so the route charges one wait per ride. The separate Pupin 13F–14F lift is marked limited use.

## Source files

The [source manifest](../data/sources/manifest.json) lists public references with file hashes and archive paths. The repository has two private downloads. Use the Morningside v1 bundle for field photos, survey notes, and a ready-to-open copy of the maps and database.

```sh
mkdir -p .cache
gh release download morningside-v1 --repo dogeheng/CampusRoute \
  --pattern campusroute-morningside-v1.zip --dir .cache
python3 -m zipfile -e .cache/campusroute-morningside-v1.zip .
```

Extract it at the project root to restore `data/raw/field-survey/` and `data/processed/morningside-v1/`. If you need the original public maps or want to open all the source links in the floor index, restore the reference bundle too.

```sh
mkdir -p .cache
gh release download resources-2026-11-06 --repo dogeheng/CampusRoute \
  --pattern campusroute-resources-2026-11-06.zip --dir .cache
python3 -m zipfile -e .cache/campusroute-resources-2026-11-06.zip .
python3 scripts/verify_resources.py
```

The bundle restores `data/raw/research_2026-11-06/`. Keep the original references and generated outputs in their respective ignored directories.
