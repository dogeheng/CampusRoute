// Turns geometry.json, the map data, and a route into projected primitives.
// Pure functions: the renderer in index.js only draws what these return.

import { isOutdoorLeg } from "../steps.js";
import { bounds, centroid } from "./projection.js";

const project3 = (projection, xy, z) => projection.project(xy, z);

function polylineLength(points) {
  let total = 0;
  for (let i = 1; i < points.length; i += 1) {
    total += Math.hypot(points[i][0] - points[i - 1][0], points[i][1] - points[i - 1][1]);
  }
  return total;
}

/**
 * Plane polyline for a connection with elevations interpolated linearly
 * between its two end locations, projected to the screen.
 */
export function edgeScreenPoints(geometry, projection, connectionId, fromId, toId) {
  const from = geometry.nodes[fromId];
  const to = geometry.nodes[toId];
  if (!from || !to) return null;
  const line = geometry.edges[connectionId];
  const plane = line && line.length >= 2 ? line.map((p) => p.slice()) : [from.xy, to.xy];
  plane[0] = from.xy;
  plane[plane.length - 1] = to.xy;
  const total = polylineLength(plane);
  let walked = 0;
  return plane.map((point, index) => {
    if (index > 0) walked += Math.hypot(point[0] - plane[index - 1][0], point[1] - plane[index - 1][1]);
    const share = total > 0 ? walked / total : index === 0 ? 0 : 1;
    return project3(projection, point, from.z + (to.z - from.z) * share);
  });
}

/**
 * The parts that do not depend on the route: ground, outdoor paths, the
 * street, and every building's floors drawn as faint outlines.
 */
export function baseScene(geometry, projection, map) {
  const ground = geometry.display.ground_elevation_m ?? 32;
  const grounds = geometry.plane.grounds ?? {};
  const campusZ = grounds.campus ? grounds.campus.elevation_m : -Infinity;
  const buildings = geometry.buildings
    .map((building) => {
      const floors = building.floors;
      const bottom = floors.length ? floors[0].elevation_m : ground;
      const top = floors.length ? floors[floors.length - 1].elevation_m : ground;
      const center = centroid(building.footprint);
      return {
        id: building.id,
        name: building.name,
        depth: projection.depth(center),
        footprint: building.footprint.map((p) => projection.project(p, bottom)),
        ghosts: floors.map((floor) => ({
          id: floor.id,
          label: floor.label,
          z: floor.elevation_m,
          below: floor.elevation_m < campusZ - 0.5, // under the campus platform
          points: floor.polygon.map((p) => projection.project(p, floor.elevation_m)),
        })),
        pillars: building.footprint.map((p) => [projection.project(p, bottom), projection.project(p, top)]),
        label: { at: projection.project(building.label_xy ?? center, top), text: building.name },
        // The top floor's outline; a name that a route slab covers moves above it.
        roof: (floors.length ? floors[floors.length - 1].polygon : building.footprint).map((p) => projection.project(p, top)),
      };
    })
    .sort((a, b) => a.depth - b.depth);

  // Outdoor paths, one line per pair of locations.
  const seen = new Set();
  const paths = [];
  for (const connection of map.connections) {
    if (connection.kind !== "outdoor_path" && !(connection.kind === "ramp" && connection.sheltered_fraction === 0)) {
      continue;
    }
    const key = [connection.from, connection.to].sort().join("\u0000");
    if (seen.has(key)) continue;
    seen.add(key);
    const points = edgeScreenPoints(geometry, projection, connection.id, connection.from, connection.to);
    if (points) paths.push(points);
  }

  const street = geometry.plane.street.map((point) => projection.project(point.xy, point.z));
  const streetLabel = street.length >= 2
    ? { at: street[street.length - 1], text: geometry.plane.street_label } // buildings hide the rest of the street
    : null;

  // The campus platform, drawn at its elevation. The polygon runs
  // west-street, east-street, east-campus, west-campus; the label goes
  // somewhere along the campus edge (west to east), wherever it fits.
  let campus = null;
  if (grounds.campus && grounds.campus.polygon && grounds.campus.polygon.length === 4) {
    const points = grounds.campus.polygon.map((p) => projection.project(p, grounds.campus.elevation_m));
    campus = { points, label: { edge: [points[3], points[2]], text: "Campus level" } };
  }

  const all = [];
  for (const building of buildings) {
    all.push(...building.footprint, ...building.pillars.flat());
  }
  all.push(...street, ...paths.flat());

  return { buildings, paths, street, streetLabel, campus, bounds: bounds(all) };
}

/** Floor polygons by floor id, with the building they belong to. */
export function indexFloors(geometry) {
  const floors = new Map();
  for (const building of geometry.buildings) {
    for (const floor of building.floors) floors.set(floor.id, { building, floor });
  }
  return floors;
}

/**
 * Projected route: one entry per leg (tagged with its step), the floors it
 * visits, start and end markers, and the bounds to fit the view to.
 */
export function routeScene(geometry, projection, route, steps, floorsById, depthOf) {
  const stepOfLeg = [];
  for (const step of steps) {
    for (let i = step.legStart; i < step.legEnd; i += 1) stepOfLeg[i] = step.index;
  }

  const legs = [];
  const fullPath = [];
  route.legs.forEach((leg, index) => {
    const points = edgeScreenPoints(geometry, projection, leg.connection_id, leg.from, leg.to);
    if (!points) return;
    const vertical = leg.kind === "elevator" || leg.kind === "stairs";
    legs.push({
      index,
      step: stepOfLeg[index] ?? null,
      kind: leg.kind,
      dashed: !vertical && isOutdoorLeg(leg, route.nodes[index], route.nodes[index + 1]),
      vertical,
      points,
    });
    fullPath.push(...(fullPath.length ? points.slice(1) : points));
  });

  // Slabs only for the floors the route walks along (a corridor, passage or
  // ramp starts or ends there), plus the start and end floors. Floors an
  // elevator or stairs only passes through stay as outlines.
  const floorIds = new Set();
  const addFloor = (id) => {
    const placed = id && geometry.nodes[id];
    if (placed && placed.floor && floorsById.has(placed.floor)) floorIds.add(placed.floor);
  };
  if (route.nodes.length) addFloor(route.nodes[0].id);
  for (const leg of route.legs) {
    if (leg.kind === "elevator" || leg.kind === "stairs") continue;
    addFloor(leg.from);
    addFloor(leg.to);
  }
  if (route.nodes.length) addFloor(route.nodes[route.nodes.length - 1].id);
  const floors = [...floorIds]
    .map((id) => floorsById.get(id))
    .map(({ building, floor }) => {
      const points = floor.polygon.map((p) => projection.project(p, floor.elevation_m));
      const leftmost = points.reduce((best, p) => (p[0] < best[0] ? p : best), points[0]);
      const rightmost = points.reduce((best, p) => (p[0] > best[0] ? p : best), points[0]);
      return {
        id: floor.id,
        building: building.id,
        buildingDepth: depthOf(building.id),
        z: floor.elevation_m,
        label: floor.label,
        ground: floor.ground ?? null,
        points,
        corridors: floor.corridors.map((line) => line.map((p) => projection.project(p, floor.elevation_m))),
        labelAt: leftmost,
        labelAtRight: rightmost,
      };
    })
    .sort((a, b) => a.buildingDepth - b.buildingDepth || a.z - b.z);

  const endpoint = (node) => {
    const placed = geometry.nodes[node.id];
    return placed ? { at: projection.project(placed.xy, placed.z), text: node.label || node.id } : null;
  };

  const fitPoints = [...fullPath];
  for (const floor of floors) fitPoints.push(...floor.points);

  return {
    legs,
    floors,
    fullPath,
    start: endpoint(route.nodes[0]),
    end: endpoint(route.nodes[route.nodes.length - 1]),
    bounds: bounds(fitPoints),
  };
}

/**
 * Marks for closed things: a red shaft through a closed elevator, or a cross
 * at the middle of a closed connection.
 */
export function closureMarks(geometry, projection, groups) {
  const marks = [];
  for (const group of groups) {
    if (group.kind === "elevator" && group.elevator) {
      const placed = group.elevator.nodes.map((id) => geometry.nodes[id]).filter(Boolean);
      if (!placed.length) continue;
      const xy = centroid(placed.map((node) => node.xy));
      const zs = placed.map((node) => node.z);
      const low = projection.project(xy, Math.min(...zs));
      const high = projection.project(xy, Math.max(...zs));
      marks.push({ key: group.key, kind: "shaft", from: low, to: high, at: [(low[0] + high[0]) / 2, (low[1] + high[1]) / 2], label: group.label });
      continue;
    }
    const connection = group.connection;
    if (!connection) continue;
    const points = edgeScreenPoints(geometry, projection, connection.id, connection.from, connection.to);
    if (!points) continue;
    const total = polylineLength(points);
    let walked = 0;
    let at = points[0];
    for (let i = 1; i < points.length; i += 1) {
      const step = Math.hypot(points[i][0] - points[i - 1][0], points[i][1] - points[i - 1][1]);
      if (walked + step >= total / 2) {
        const share = step > 0 ? (total / 2 - walked) / step : 0;
        at = [points[i - 1][0] + (points[i][0] - points[i - 1][0]) * share, points[i - 1][1] + (points[i][1] - points[i - 1][1]) * share];
        break;
      }
      walked += step;
    }
    marks.push({ key: group.key, kind: "cross", at, label: group.label });
  }
  return marks;
}
