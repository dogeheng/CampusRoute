// Turns an /api/route response into readable steps. Pure functions only: the
// panel renders the result and the map can reuse the same grouping, because
// every step keeps the range of legs it covers (legStart inclusive, legEnd
// exclusive; legs[i] joins nodes[i] and nodes[i + 1]).
//
// Merge rules:
//   corridor      consecutive corridor legs on one building floor -> one "walk" step
//   outdoor_path  consecutive outdoor legs -> one "outdoors" step
//   elevator      consecutive elevator legs -> one step, first floor to last floor
//   stairs        consecutive stair legs -> one step, first floor to last floor
//   passage, ramp one step per leg
// A corridor leg that changes floor or building also stands alone.

import { floorName, levelName } from "./format.js";

/** Step kinds a person can report as closed. */
export const CLOSABLE_KINDS = new Set(["elevator", "stairs", "passage", "ramp"]);

/**
 * Whether a leg is outdoors: both ends are outdoor locations, or both ends are
 * inside and the data says the connection has no shelter at all
 * (sheltered_fraction 0, an open-air walkway). A door between a building and
 * the outdoors, with one end on each side, never counts. An unknown
 * sheltered_fraction does not count as outdoors.
 */
export function isOutdoorLeg(leg, from, to) {
  const fromOutside = from.building === "Outdoors";
  const toOutside = to.building === "Outdoors";
  if (fromOutside && toOutside) return true;
  if (fromOutside || toOutside) return false;
  return leg.sheltered_fraction === 0;
}

const sameFloor = (a, b) => a.building === b.building && a.floor_label === b.floor_label;

function stepKind(leg) {
  switch (leg.kind) {
    case "corridor":
      return "walk";
    case "outdoor_path":
      return "outdoors";
    default:
      return leg.kind; // elevator, stairs, passage, ramp
  }
}

// Whether leg `next` (index lastIndex + 1) continues the step that started at
// leg startIndex. legs[i] runs from nodes[i] to nodes[i + 1].
function continues(kind, nodes, startIndex, lastIndex, next) {
  switch (kind) {
    case "walk": {
      const floor = nodes[startIndex];
      return (
        next.kind === "corridor" &&
        sameFloor(floor, nodes[startIndex + 1]) &&
        sameFloor(floor, nodes[lastIndex + 2])
      );
    }
    case "outdoors":
      return next.kind === "outdoor_path";
    case "elevator":
    case "stairs":
      return next.kind === kind;
    default:
      return false;
  }
}

/**
 * Short, readable name for a node used as a destination ("Room 601",
 * "the east stair landing"), or null when it is only a corridor waypoint or
 * the floor itself.
 */
export function placeName(node) {
  if (!node || !node.label) return null;
  if (node.kind === "room") return node.label;
  if (/waypoint/i.test(node.label)) return null;
  const prefix = `${node.building} ${node.floor_label}`;
  if (node.label === prefix) return null;
  if (node.label.startsWith(`${prefix} `)) {
    const rest = node.label.slice(prefix.length + 1);
    return /^(Room\b|\d)/.test(rest) ? rest : `the ${rest}`;
  }
  return node.label;
}

function verticalDirection(from, to) {
  if (typeof from.elevation_m !== "number" || typeof to.elevation_m !== "number") return "";
  if (to.elevation_m > from.elevation_m) return " up";
  if (to.elevation_m < from.elevation_m) return " down";
  return "";
}

function describe(kind, from, to) {
  const place = placeName(to);
  switch (kind) {
    case "walk":
    {
      const along = `Walk along ${floorName(from.building, from.floor_label)}`;
      return place ? `${along} to ${place}` : along;
    }
    case "outdoors":
      return place ? `Walk outdoors to ${place}` : "Walk outdoors";
    case "elevator":
    case "stairs": {
      const what = kind === "elevator" ? "the elevator" : `the stairs${verticalDirection(from, to)}`;
      if (from.building !== to.building) {
        return `Take ${what} from ${floorName(from.building, from.floor_label)} to ${floorName(to.building, to.floor_label)}`;
      }
      return `Take ${what} from ${levelName(from.floor_label)} to ${levelName(to.floor_label)}`;
    }
    case "passage":
      if (from.building === "Outdoors" && to.building !== "Outdoors") {
        return `Enter ${to.building} at ${levelName(to.floor_label)}`;
      }
      if (to.building === "Outdoors" && from.building !== "Outdoors") {
        return `Leave ${from.building} at ${levelName(from.floor_label)}`;
      }
      if (from.building !== to.building) {
        return `Cross from ${floorName(from.building, from.floor_label)} into ${floorName(to.building, to.floor_label)}`;
      }
      return place ? `Go through the passage to ${place}` : "Go through the passage";
    case "ramp":
      return place ? `Take the ramp to ${place}` : "Take the ramp";
    default:
      return place ? `Continue to ${place}` : "Continue";
  }
}

// Section a step is listed under: the floor where it starts, or "Outdoors".
function sectionOf(from) {
  if (from.building === "Outdoors") return { key: "Outdoors", title: "Outdoors", floorId: null };
  return {
    key: `${from.building}|${from.floor_label}`,
    title: floorName(from.building, from.floor_label),
    floorId: from.floor_id ?? `${from.building}:${from.floor_label}`,
  };
}

/**
 * @param {{nodes: object[], legs: object[]}} route  /api/route "ok" response
 * @returns {Array<{index, kind, legStart, legEnd, from, to, time_s, distance_m,
 *                  connectionIds, text, section, closable, outdoor}>}
 */
export function buildSteps(route) {
  const { nodes, legs } = route;
  const steps = [];
  let start = 0;
  while (start < legs.length) {
    const kind = stepKind(legs[start]);
    let end = start + 1;
    while (end < legs.length && continues(kind, nodes, start, end - 1, legs[end])) {
      end += 1;
    }
    const covered = legs.slice(start, end);
    const from = nodes[start];
    const to = nodes[end];
    const time = covered.reduce((sum, leg) => sum + leg.time_s, 0);
    const distance = covered.every((leg) => typeof leg.distance_m === "number")
      ? covered.reduce((sum, leg) => sum + leg.distance_m, 0)
      : null;
    steps.push({
      index: steps.length,
      kind,
      legStart: start,
      legEnd: end,
      from,
      to,
      time_s: time,
      distance_m: distance,
      connectionIds: covered.map((leg) => leg.connection_id),
      text: describe(kind, from, to),
      section: sectionOf(from),
      closable: CLOSABLE_KINDS.has(kind),
      outdoor: covered.every((leg, i) => isOutdoorLeg(leg, nodes[start + i], nodes[start + i + 1])),
    });
    start = end;
  }
  return steps;
}

/** Consecutive steps under the same section title. */
export function groupSections(steps) {
  const sections = [];
  for (const step of steps) {
    const last = sections[sections.length - 1];
    if (last && last.key === step.section.key) {
      last.steps.push(step);
    } else {
      sections.push({ ...step.section, steps: [step] });
    }
  }
  return sections;
}

/**
 * Number of rides and flights: each elevator or stair leg counts once, so a
 * transfer between two rides counts as two level changes.
 */
export function levelChanges(legs) {
  return legs.filter((leg) => leg.kind === "elevator" || leg.kind === "stairs").length;
}
