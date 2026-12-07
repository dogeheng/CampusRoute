#!/usr/bin/env python3
"""Build apps/web/data/geometry.json for the web map.

Reads the annotated dataset (data/annotations/morningside-v1/dataset.json) and
the hand-maintained layout (apps/web/data/layout.json) and writes plane
positions, elevations, floor slabs and edge polylines in one campus plane: the
orthophoto pixel grid described in dataset.json estimate_notes.aerial_image.

Run from anywhere: python3 scripts/build_web_data.py
Standard library only; Python 3.9 or newer.
"""

import argparse
import json
import math
import statistics
import sys
from collections import Counter, defaultdict
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
DEFAULT_DATASET = ROOT / "data" / "annotations" / "morningside-v1" / "dataset.json"
DEFAULT_LAYOUT = ROOT / "apps" / "web" / "data" / "layout.json"
DEFAULT_OUTPUT = ROOT / "apps" / "web" / "data" / "geometry.json"

AXES = {"u", "-u", "v", "-v"}


class LayoutError(Exception):
    """A problem in the input files that the author has to fix."""


def load_json(path):
    try:
        with open(path, encoding="utf-8") as handle:
            return json.load(handle)
    except FileNotFoundError:
        raise LayoutError(f"{path} not found")
    except json.JSONDecodeError as error:
        raise LayoutError(f"{path}: invalid JSON at line {error.lineno}: {error.msg}")


def rounded(point):
    return [round(point[0], 1), round(point[1], 1)]


class BuildingFrame:
    """Maps [u, v] in a building's local frame to campus-plane pixels.

    u runs along the street (west to east) and v from the street face to the
    campus face; both are 0..1 over the footprint's bounding box in a frame
    rotated by the street bearing.
    """

    def __init__(self, name, footprint, axis_deg):
        if not isinstance(footprint, list) or len(footprint) < 3:
            raise LayoutError(f"building {name}: footprint needs at least three [x, y] points")
        angle = math.radians(axis_deg)
        self.along = (math.cos(angle), math.sin(angle))
        self.across = (-math.sin(angle), math.cos(angle))
        a_values = [self._dot(p, self.along) for p in footprint]
        b_values = [self._dot(p, self.across) for p in footprint]
        self.a0, self.a1 = min(a_values), max(a_values)
        self.b0, self.b1 = min(b_values), max(b_values)
        if self.a1 - self.a0 <= 0 or self.b1 - self.b0 <= 0:
            raise LayoutError(f"building {name}: footprint has no area")

    @staticmethod
    def _dot(point, axis):
        return point[0] * axis[0] + point[1] * axis[1]

    def to_plane(self, u, v):
        a = self.a0 + u * (self.a1 - self.a0)
        b = self.b0 + v * (self.b1 - self.b0)
        return (a * self.along[0] + b * self.across[0], a * self.along[1] + b * self.across[1])

    def to_local(self, point):
        a = self._dot(point, self.along)
        b = self._dot(point, self.across)
        return ((a - self.a0) / (self.a1 - self.a0), (b - self.b0) / (self.b1 - self.b0))


class DrawingTransform:
    """Maps a floor drawing's coordinates into the campus plane."""

    def __init__(self, floor_id, drawing, axes, frame, target):
        outline = next((g["points"] for g in drawing.get("geometry", []) if g.get("kind") == "outline"), None)
        if outline:
            xs = [p[0] for p in outline]
            ys = [p[1] for p in outline]
            self.x0, self.x1, self.y0, self.y1 = min(xs), max(xs), min(ys), max(ys)
        else:
            self.x0, self.x1, self.y0, self.y1 = 0, drawing["width"], 0, drawing["height"]
        if self.x1 <= self.x0 or self.y1 <= self.y0:
            raise LayoutError(f"floor {floor_id}: drawing outline has no area")
        self.axes = axes
        self.frame = frame
        self.target = target

    def to_local(self, x, y):
        fx = (x - self.x0) / (self.x1 - self.x0)
        fy = (y - self.y0) / (self.y1 - self.y0)
        local = {"u": 0.0, "v": 0.0}
        for spec, value in zip(self.axes, (fx, fy)):
            axis = spec[-1]
            local[axis] = 1.0 - value if spec.startswith("-") else value
        u0, v0, u1, v1 = self.target
        return (u0 + local["u"] * (u1 - u0), v0 + local["v"] * (v1 - v0))

    def to_plane(self, x, y):
        return self.frame.to_plane(*self.to_local(x, y))


def floor_key(location):
    if location.get("floor_id"):
        return location["floor_id"]
    if location.get("kind") == "floor":
        return location["id"]
    if location.get("building") and location.get("floor_label"):
        return f"{location['building']}:{location['floor_label']}"
    return None


def node_suffix(location):
    if location.get("kind") == "floor":
        return "floor"
    parts = location["id"].split(":")
    return parts[-1] if len(parts) >= 3 else location["id"]


def build(dataset, layout):
    plane = layout.get("plane", {})
    axis_deg = plane.get("street_axis_deg")
    if axis_deg is None:
        raise LayoutError("layout.json: plane.street_axis_deg is required")

    floors = {floor["id"]: floor for floor in dataset["floors"]}
    locations = {location["id"]: location for location in dataset["locations"]}

    # Building frames and per-floor drawing transforms.
    frames = {}
    for name, config in layout.get("buildings", {}).items():
        frames[name] = BuildingFrame(name, config.get("footprint"), axis_deg)
        axes = config.get("drawing_axes", ["u", "v"])
        if len(axes) != 2 or not set(axes) <= AXES or {a[-1] for a in axes} != {"u", "v"}:
            raise LayoutError(f"building {name}: drawing_axes must name u and v once each, got {axes}")

    transforms = {}
    for floor in dataset["floors"]:
        drawing = floor.get("map")
        if not drawing:
            continue
        building = floor["building"]
        if building not in frames:
            raise LayoutError(f"floor {floor['id']} has a drawing but layout.json has no building {building!r}")
        config = layout["buildings"][building]
        target = config.get("floors", {}).get(floor["id"], {}).get("target", [0, 0, 1, 1])
        transforms[floor["id"]] = DrawingTransform(floor["id"], drawing, config.get("drawing_axes", ["u", "v"]),
                                                   frames[building], target)

    def marker_point(floor_id, candidate):
        transform = transforms.get(floor_id)
        if transform is None:
            return None
        if isinstance(candidate, list):
            return transform.to_plane(candidate[0], candidate[1])
        for point in floors[floor_id]["map"].get("points", []):
            if point.get("id") == candidate:
                return transform.to_plane(point["x"], point["y"])
        return None

    # Outdoor positions from the orthophoto centerlines.
    ortho_ends = defaultdict(list)
    for connection in dataset["connections"]:
        line = (connection.get("estimate") or {}).get("ortho_polyline_px")
        if line:
            ortho_ends[connection["from_id"]].append(line[0])
            ortho_ends[connection["to_id"]].append(line[-1])

    # Floor elevations: the floor location, else any location on the floor.
    floor_elevation = {}
    for location in dataset["locations"]:
        key = floor_key(location)
        if key and location.get("elevation_m") is not None:
            if location["id"] == key or key not in floor_elevation:
                floor_elevation[key] = location["elevation_m"]

    node_overrides = layout.get("nodes", {})
    nodes = {}
    sources = Counter()
    problems = []
    for location in dataset["locations"]:
        node_id = location["id"]
        building = location.get("building")
        key = floor_key(location)
        xy = None
        source = None
        elevation = location.get("elevation_m")

        override = node_overrides.get(node_id)
        if override:
            xy, source = override["xy"], "override"
            if elevation is None:
                elevation = override.get("elevation_m")
        elif node_id in ortho_ends:
            points = ortho_ends[node_id]
            xy = (sum(p[0] for p in points) / len(points), sum(p[1] for p in points) / len(points))
            source = "ortho"
        elif location.get("map_xy") and key in transforms:
            xy, source = transforms[key].to_plane(*location["map_xy"]), "map_xy"
        elif building in frames:
            config = layout["buildings"][building]
            suffix = node_suffix(location)
            specific = config.get("nodes", {}).get(node_id)
            if isinstance(specific, list):
                xy, source = frames[building].to_plane(*specific), "node_anchor"
            else:
                candidates = (specific or {}).get("markers") or config.get("markers", {}).get(suffix, [])
                for candidate in candidates:
                    xy = marker_point(key, candidate)
                    if xy is not None:
                        source = "marker"
                        break
                if xy is None and suffix in config.get("anchors", {}):
                    xy, source = frames[building].to_plane(*config["anchors"][suffix]), "anchor"
                if xy is None:
                    xy, source = frames[building].to_plane(0.5, 0.5), "center"
        if xy is None:
            problems.append(f"{node_id}: no position (no map_xy, orthophoto line, building layout, or override)")
            continue
        if elevation is None:
            elevation = floor_elevation.get(key)
        if elevation is None:
            problems.append(f"{node_id}: no elevation_m (add one in layout.json nodes)")
            continue
        sources[source] += 1
        nodes[node_id] = {"xy": rounded(xy), "z": elevation, "floor": key, "src": source}

    if problems:
        raise LayoutError("cannot place every location:\n  " + "\n  ".join(problems))

    # Elevator shafts are vertical, but each floor drawing is fitted to the
    # footprint on its own, so one elevator's landings land a few meters
    # apart. Put every landing of an elevator (a connected group of elevator
    # connections) at the mean of the drawing-based positions.
    parent = {}

    def find(node):
        while parent.setdefault(node, node) != node:
            parent[node] = parent[parent[node]]
            node = parent[node]
        return node

    for connection in dataset["connections"]:
        if connection.get("kind") == "elevator":
            parent[find(connection["from_id"])] = find(connection["to_id"])
    shafts = defaultdict(list)
    for node_id in parent:
        if node_id in nodes:
            shafts[find(node_id)].append(node_id)
    aligned = 0
    for members in shafts.values():
        trusted = [nodes[n]["xy"] for n in members if nodes[n]["src"] in ("map_xy", "marker", "node_anchor")]
        points = trusted or [nodes[n]["xy"] for n in members]
        mean = rounded((sum(p[0] for p in points) / len(points), sum(p[1] for p in points) / len(points)))
        for node_id in members:
            if nodes[node_id]["src"] != "override":
                nodes[node_id]["xy"] = mean
                aligned += 1

    # Edge polylines.
    edges = {}
    edge_sources = Counter()
    for connection in dataset["connections"]:
        estimate = connection.get("estimate") or {}
        line = None
        if estimate.get("ortho_polyline_px"):
            line = [rounded(p) for p in estimate["ortho_polyline_px"]]
            edge_sources["ortho"] += 1
        elif estimate.get("map_centerline"):
            key = floor_key(locations[connection["from_id"]])
            if key in transforms:
                line = [rounded(transforms[key].to_plane(*p)) for p in estimate["map_centerline"]]
                edge_sources["map_centerline"] += 1
            else:
                edge_sources["centerline_without_drawing"] += 1
        if line:
            edges[connection["id"]] = line
        else:
            edge_sources["straight"] += 1

    # Entry floors: a passage between an outdoor location and a location in a
    # building makes the building end's floor an entry floor. The outdoor
    # end's elevation says which ground it opens onto: the campus platform or
    # West 120th Street. An outdoor end with no elevation is skipped.
    display = layout.get("display", {})
    campus_min = display.get("campus_level_min_elevation_m")
    if campus_min is None:
        raise LayoutError("layout.json: display.campus_level_min_elevation_m is required")

    def ground_of(elevation):
        return "campus" if elevation >= campus_min else "street"

    floor_ground = {}
    for connection in dataset["connections"]:
        if connection.get("kind") != "passage":
            continue
        ends = (locations[connection["from_id"]], locations[connection["to_id"]])
        outside = [end for end in ends if end.get("kind") == "outdoor"]
        inside = [end for end in ends if end.get("kind") != "outdoor"]
        if len(outside) != 1 or len(inside) != 1 or outside[0].get("elevation_m") is None:
            continue
        key = floor_key(inside[0])
        ground = ground_of(outside[0]["elevation_m"])
        if floor_ground.get(key, ground) != ground:
            raise LayoutError(f"floor {key} opens onto both the campus and the street")
        floor_ground[key] = ground

    ground_elevations = defaultdict(list)
    for location in dataset["locations"]:
        if location.get("kind") == "outdoor" and location.get("elevation_m") is not None:
            ground_elevations[ground_of(location["elevation_m"])].append(location["elevation_m"])
    if not ground_elevations["campus"] or not ground_elevations["street"]:
        raise LayoutError("need outdoor locations with an elevation on both the campus and the street")

    # The campus ground, drawn approximately: a rectangle in the street-aligned
    # frame from the middle of the buildings to past the farthest campus
    # location, as long as the row of buildings.
    angle = math.radians(axis_deg)
    along = (math.cos(angle), math.sin(angle))
    across = (-math.sin(angle), math.cos(angle))
    meters_per_px = plane.get("meters_per_px", 0.1905)
    margin_px = display.get("campus_ground_margin_m", 12) / meters_per_px

    def aligned_frame(point):
        return (point[0] * along[0] + point[1] * along[1], point[0] * across[0] + point[1] * across[1])

    def from_aligned(a, b):
        return rounded((a * along[0] + b * across[0], a * along[1] + b * across[1]))

    footprint_points = [aligned_frame(p) for config in layout.get("buildings", {}).values() for p in config["footprint"]]
    campus_points = [aligned_frame(nodes[l["id"]]["xy"]) for l in dataset["locations"]
                     if l.get("kind") == "outdoor" and l.get("elevation_m") is not None
                     and ground_of(l["elevation_m"]) == "campus"]
    a0 = min(p[0] for p in footprint_points + campus_points) - margin_px
    a1 = max(p[0] for p in footprint_points + campus_points) + margin_px
    b0 = statistics.mean(p[1] for p in footprint_points)
    b1 = max(p[1] for p in footprint_points + campus_points) + margin_px
    campus_polygon = [from_aligned(a0, b0), from_aligned(a1, b0), from_aligned(a1, b1), from_aligned(a0, b1)]

    # Buildings with their floors, lowest first.
    buildings = []
    for name, config in layout.get("buildings", {}).items():
        frame = frames[name]
        footprint = [rounded(p) for p in config["footprint"]]
        building_floors = []
        for floor in dataset["floors"]:
            if floor["building"] != name:
                continue
            elevation = floor_elevation.get(floor["id"])
            if elevation is None:
                problems.append(f"floor {floor['id']}: no elevation on any of its locations")
                continue
            transform = transforms.get(floor["id"])
            polygon = footprint
            corridors = []
            if transform:
                drawing = floor["map"]
                outline = next((g["points"] for g in drawing.get("geometry", []) if g.get("kind") == "outline"), None)
                if outline and config.get("floors", {}).get(floor["id"], {}).get("target") is None:
                    polygon = [rounded(transform.to_plane(*p)) for p in outline]
                corridors = [[rounded(transform.to_plane(*p)) for p in g["points"]]
                             for g in drawing.get("geometry", []) if g.get("kind") == "corridor_alignment"]
            building_floors.append({
                "id": floor["id"],
                "label": floor["label"],
                "elevation_m": elevation,
                "has_drawing": transform is not None,
                "polygon": polygon,
                "corridors": corridors,
                "ground": floor_ground.get(floor["id"]),
            })
        building_floors.sort(key=lambda f: f["elevation_m"])
        label_u, label_v = config.get("label_anchor", [0.5, 0.5])
        buildings.append({
            "id": name,
            "name": config.get("name", name),
            "approximate": bool(config.get("approximate")),
            "footprint": footprint,
            "label_xy": rounded(frame.to_plane(label_u, label_v)),
            "floors": building_floors,
        })
    if problems:
        raise LayoutError("\n  ".join(problems))

    street = []
    for node_id in plane.get("street", []):
        if node_id not in nodes:
            raise LayoutError(f"layout.json plane.street: unknown location {node_id}")
        street.append({"xy": nodes[node_id]["xy"], "z": nodes[node_id]["z"]})

    geometry = {
        "version": 1,
        "plane": {
            "units": "orthophoto px",
            "meters_per_px": plane.get("meters_per_px", 0.1905),
            "street_axis_deg": axis_deg,
            "street": street,
            "street_label": plane.get("street_label", ""),
            "grounds": {
                "campus": {
                    "elevation_m": round(statistics.median(ground_elevations["campus"]), 2),
                    "polygon": campus_polygon,
                    "approximate": True,
                },
                "street": {"elevation_m": round(statistics.median(ground_elevations["street"]), 2)},
            },
        },
        "display": display,
        "buildings": buildings,
        "nodes": nodes,
        "edges": edges,
    }
    stats = (
        f"{len(nodes)} nodes placed ("
        + ", ".join(f"{name} {count}" for name, count in sources.most_common())
        + f"); {len(edges)} of {len(dataset['connections'])} edges have polylines ("
        + ", ".join(f"{name} {count}" for name, count in edge_sources.most_common() if name != "straight")
        + f"; {edge_sources['straight']} drawn straight); "
        + f"{sum(len(b['floors']) for b in buildings)} floors, {len(transforms)} with drawings; "
        + f"{aligned} elevator landings aligned into {len(shafts)} shafts; "
        + f"{len(floor_ground)} entry floors ("
        + ", ".join(f"{key} {ground}" for key, ground in sorted(floor_ground.items()))
        + ")"
    )
    return geometry, stats


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--dataset", type=Path, default=DEFAULT_DATASET)
    parser.add_argument("--layout", type=Path, default=DEFAULT_LAYOUT)
    parser.add_argument("--output", type=Path, default=DEFAULT_OUTPUT)
    args = parser.parse_args(argv)

    try:
        geometry, stats = build(load_json(args.dataset), load_json(args.layout))
    except LayoutError as error:
        print(f"build_web_data: {error}", file=sys.stderr)
        return 1

    args.output.parent.mkdir(parents=True, exist_ok=True)
    with open(args.output, "w", encoding="utf-8") as handle:
        json.dump(geometry, handle, separators=(",", ":"), ensure_ascii=False)
        handle.write("\n")
    size_kb = args.output.stat().st_size / 1024
    print(f"build_web_data: wrote {args.output} ({size_kb:.0f} KB)")
    print(f"build_web_data: {stats}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
