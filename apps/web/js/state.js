// Central application state. Modules read with getState(), change it with
// setState(), and react with subscribe(); nothing else holds shared data.
// The map view (next step) only needs to subscribe.

/**
 * @typedef {Object} RouteResult
 * @property {'idle'|'loading'|'ok'|'no_route'|'same'|'error'} status
 * @property {object|null} data       /api/route response for the chosen options
 * @property {object|null} baseline   fastest route with the same closures, when an option is on
 * @property {Array} steps            buildSteps(data) output
 * @property {{kind: string}|null} error
 */

const initial = {
  // /api/map payload plus lookup tables (see indexMap in main.js).
  map: null,
  mapStatus: "loading", // loading | ready | error

  from: null, // location id
  to: null,
  fromLabel: null, // text shown in the field; falls back to the location label
  toLabel: null,
  stepFree: false,
  covered: false,
  cuidStreetAccess: false,
  closed: [], // closure tokens, see closures.js

  /** @type {RouteResult} */
  route: { status: "idle", data: null, baseline: null, steps: [], error: null },

  // Index into route.steps of the step under the pointer or keyboard focus.
  highlightedStep: null,

  // Floor id -> "campus" | "street" for floors with a door to that ground;
  // set by the map once geometry.json has loaded, null until then.
  floorGrounds: null,
};

let state = { ...initial };
const listeners = new Set();

export function getState() {
  return state;
}

export function setState(patch) {
  const next = { ...state, ...patch };
  const changed = Object.keys(patch).filter((key) => state[key] !== next[key]);
  if (changed.length === 0) {
    return;
  }
  const previous = state;
  state = next;
  for (const listener of listeners) {
    listener(state, previous, changed);
  }
}

/** Calls listener(state, previous, changedKeys) after every change. */
export function subscribe(listener) {
  listeners.add(listener);
  return () => listeners.delete(listener);
}

/** The engine mode string for the current options ("fastest" when none). */
export function modeParam(current = state) {
  const modes = [];
  if (current.stepFree) modes.push("step-free");
  if (current.covered) modes.push("weather-protected");
  return modes.length ? modes.join(",") : "fastest";
}

// --- URL hash -------------------------------------------------------------

/** Reads from/to/options/closed from a location hash (cuid=1 is CUID street access). */
export function readHash(hash) {
  const params = new URLSearchParams(hash.replace(/^#/, ""));
  const list = (params.get("closed") || "").split(",").filter(Boolean);
  return {
    from: params.get("from") || null,
    to: params.get("to") || null,
    stepFree: params.get("step_free") === "1",
    covered: params.get("covered") === "1",
    cuidStreetAccess: params.get("cuid") === "1",
    closed: [...new Set(list)],
  };
}

export function writeHash(current = state) {
  const params = new URLSearchParams();
  if (current.from) params.set("from", current.from);
  if (current.to) params.set("to", current.to);
  if (current.stepFree) params.set("step_free", "1");
  if (current.covered) params.set("covered", "1");
  if (current.cuidStreetAccess) params.set("cuid", "1");
  if (current.closed.length) params.set("closed", current.closed.join(","));
  const text = params.toString();
  return text ? `#${text}` : "";
}
