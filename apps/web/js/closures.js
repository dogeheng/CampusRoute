// What the person has marked closed, and how that maps onto connection ids.
//
// state.closed holds closure tokens:
//   "@<landing id>"   a whole elevator: every elevator connection in the
//                     connected component of elevator edges that contains
//                     this landing (the token uses the smallest landing id)
//   "<connection id>" one directed connection; a stair, passage or ramp step
//                     adds its connections and their reverse connections
// Tokens are what the URL hash stores; closureParams() turns them into the
// closed and closed_elevators parameters of /api/route.

import { floorName, levelName } from "./format.js";

const KIND_NAMES = {
  elevator: "Elevator",
  stairs: "Stairs",
  passage: "Passage",
  ramp: "Ramp",
  corridor: "Corridor",
  outdoor_path: "Outdoor path",
};

/**
 * Groups elevator connections into elevators (connected components over
 * elevator edges, either direction). Returns {byNode, byKey}.
 */
export function indexElevators(connections, locationsById) {
  const parent = new Map();
  const find = (node) => {
    let root = node;
    while (parent.has(root) && parent.get(root) !== root) root = parent.get(root);
    let cursor = node;
    while (cursor !== root) {
      const next = parent.get(cursor);
      parent.set(cursor, root);
      cursor = next;
    }
    return root;
  };
  const elevatorEdges = connections.filter((connection) => connection.kind === "elevator");
  for (const edge of elevatorEdges) {
    for (const node of [edge.from, edge.to]) if (!parent.has(node)) parent.set(node, node);
    const a = find(edge.from);
    const b = find(edge.to);
    if (a !== b) parent.set(a, b);
  }

  const groups = new Map();
  for (const edge of elevatorEdges) {
    const root = find(edge.from);
    if (!groups.has(root)) groups.set(root, { ids: [], nodes: new Set() });
    const group = groups.get(root);
    group.ids.push(edge.id);
    group.nodes.add(edge.from);
    group.nodes.add(edge.to);
  }

  const byNode = new Map();
  const byKey = new Map();
  for (const group of groups.values()) {
    const nodes = [...group.nodes].sort();
    const key = nodes[0];
    const landings = nodes
      .map((id) => locationsById.get(id))
      .filter(Boolean)
      .sort((a, b) => (a.elevation_m ?? 0) - (b.elevation_m ?? 0));
    const elevator = { key, ids: group.ids, nodes, landings };
    byKey.set(key, elevator);
    for (const node of nodes) byNode.set(node, elevator);
  }
  return { byNode, byKey };
}

function elevatorLabel(elevator) {
  const first = elevator.landings[0];
  const last = elevator.landings[elevator.landings.length - 1];
  if (!first) return "Elevator";
  const range =
    first === last ? levelName(first.floor_label) : `${levelName(first.floor_label)}–${levelName(last.floor_label)}`;
  return `${first.building} elevator, ${range}`;
}

/** True when a token still names something in the map data. */
export function isKnownToken(token, map) {
  if (token.startsWith("@")) return map.elevators.byKey.has(token.slice(1));
  return map.connectionsById.has(token);
}

/**
 * Request parameters for the server: {closed: connection ids, closedElevators:
 * one landing id per elevator}. The server expands each elevator itself, so
 * the URL stays short however many connections an elevator has.
 */
export function closureParams(tokens, map) {
  const closed = [];
  const closedElevators = [];
  for (const token of tokens) {
    if (token.startsWith("@")) {
      if (map.elevators.byKey.has(token.slice(1))) closedElevators.push(token.slice(1));
    } else if (map.connectionsById.has(token)) {
      closed.push(token);
    }
  }
  return { closed, closedElevators };
}

/**
 * Tokens that close what a step uses: the whole elevator for an elevator
 * step, otherwise each leg plus every connection running the opposite way
 * between the same two locations (each direction is its own record).
 */
export function closureTokens(step, legs, map) {
  const tokens = new Set();
  for (const leg of legs) {
    if (step.kind === "elevator" && leg.kind === "elevator") {
      const elevator = map.elevators.byNode.get(leg.from);
      if (elevator) {
        tokens.add(`@${elevator.key}`);
        continue;
      }
    }
    tokens.add(leg.connection_id);
    for (const connection of map.connections) {
      if (connection.from === leg.to && connection.to === leg.from) tokens.add(connection.id);
    }
  }
  return [...tokens];
}

/**
 * One entry per closed thing for the Closed list and the map: a whole
 * elevator, or the connections between one pair of locations.
 * Each entry: {key, tokens, ids, kind, label, elevator?}
 */
export function closureGroups(tokens, map) {
  const groups = new Map();
  for (const token of tokens) {
    if (token.startsWith("@")) {
      const elevator = map.elevators.byKey.get(token.slice(1));
      if (!elevator) continue;
      groups.set(token, {
        key: token,
        tokens: [token],
        ids: elevator.ids,
        kind: "elevator",
        label: elevatorLabel(elevator),
        elevator,
      });
      continue;
    }
    const connection = map.connectionsById.get(token);
    if (!connection) continue;
    const key = [connection.from, connection.to].sort().join("\u0000");
    if (!groups.has(key)) {
      groups.set(key, { key, tokens: [], ids: [], kind: connection.kind, label: pairLabel(connection, map), connection });
    }
    groups.get(key).tokens.push(token);
    groups.get(key).ids.push(token);
  }
  return [...groups.values()];
}

function pairLabel(connection, map) {
  const from = map.locationsById.get(connection.from);
  const to = map.locationsById.get(connection.to);
  const kind = KIND_NAMES[connection.kind] || "Connection";
  if (!from || !to) return kind;
  if (from.building === to.building && from.building !== "Outdoors") {
    return `${kind} between ${from.building} ${levelName(from.floor_label)} and ${levelName(to.floor_label)}`;
  }
  return `${kind} between ${floorName(from.building, from.floor_label)} and ${floorName(to.building, to.floor_label)}`;
}
