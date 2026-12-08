// Entry point: loads the map data, wires the controls to the central state,
// keeps the URL hash in sync, and requests routes.

import { fetchMap, fetchRoute } from "./api.js";
import { mountMap } from "./map/index.js";
import { mountPanel } from "./panel.js";
import { buildSearchIndex, PlaceCombobox } from "./search.js";
import { getState, modeParam, readHash, setState, subscribe, writeHash } from "./state.js";
import { closureParams, closureTokens, indexElevators, isKnownToken } from "./closures.js";
import { buildSteps } from "./steps.js";

// Filled in only when the person asks for an example; the page starts empty.
const EXAMPLE_ROUTE = { from: "Mudd:4F", to: "Pupin:6F:room_601" };
const ROUTE_KEYS = ["from", "to", "stepFree", "covered", "cuidStreetAccess", "closed"];

const $ = (selector) => document.querySelector(selector);

let searchItems = [];

// --- map data ------------------------------------------------------------

function indexMap(map) {
  const locationsById = new Map(map.locations.map((location) => [location.id, location]));
  return {
    ...map,
    locationsById,
    connectionsById: new Map(map.connections.map((connection) => [connection.id, connection])),
    elevators: indexElevators(map.connections, locationsById),
  };
}

async function loadMap() {
  setState({ mapStatus: "loading" });
  try {
    const map = indexMap(await fetchMap());
    searchItems = buildSearchIndex(map, map.locationsById);
    setState({ map, mapStatus: "ready" });
    applyHash();
  } catch (error) {
    console.warn("campusroute: map request failed", error);
    setState({ mapStatus: "error" });
  }
}

// --- URL hash ------------------------------------------------------------

function applyHash() {
  const { map } = getState();
  if (!map) return;
  const parsed = readHash(window.location.hash);
  // Ids that are not in the map would make every request fail; drop them.
  const closed = parsed.closed.filter((token) => isKnownToken(token, map));
  const current = getState();
  setState({
    from: parsed.from,
    to: parsed.to,
    fromLabel: parsed.from === current.from ? current.fromLabel : null,
    toLabel: parsed.to === current.to ? current.toLabel : null,
    stepFree: parsed.stepFree,
    covered: parsed.covered,
    cuidStreetAccess: parsed.cuidStreetAccess,
    closed: sameList(closed, current.closed) ? current.closed : closed,
  });
}

function sameList(a, b) {
  return a.length === b.length && a.every((value, index) => value === b[index]);
}

function syncHash() {
  const hash = writeHash(getState());
  if (hash !== window.location.hash) {
    history.replaceState(null, "", hash || window.location.pathname + window.location.search);
  }
}

// --- routing -------------------------------------------------------------

let requestSeq = 0;
let controller = null;

async function requestRoute() {
  const state = getState();
  if (!state.map) return;
  controller?.abort();
  controller = null;
  const seq = ++requestSeq;

  if (!state.from || !state.to) {
    setState({ route: { status: "idle", data: null, baseline: null, steps: [], error: null }, highlightedStep: null });
    return;
  }
  if (state.from === state.to) {
    setState({ route: { status: "same", data: null, baseline: null, steps: [], error: null }, highlightedStep: null });
    return;
  }

  controller = new AbortController();
  const { signal } = controller;
  // Keep the previous route visible (dimmed) while the new one loads.
  setState({ route: { ...state.route, status: "loading", error: null } });

  const mode = modeParam(state);
  const request = { from: state.from, to: state.to, cuidStreetAccess: state.cuidStreetAccess,
                    ...closureParams(state.closed, state.map) };
  try {
    const [data, baseline] = await Promise.all([
      fetchRoute({ ...request, mode }, signal),
      mode === "fastest" ? Promise.resolve(null) : fetchRoute({ ...request, mode: "fastest" }, signal).catch(() => null),
    ]);
    if (seq !== requestSeq) return; // a newer request superseded this one
    if (data.status === "ok") {
      setState({ route: { status: "ok", data, baseline, steps: buildSteps(data), error: null }, highlightedStep: null });
    } else {
      setState({ route: { status: "no_route", data: null, baseline: null, steps: [], error: null }, highlightedStep: null });
    }
  } catch (error) {
    if (error.name === "AbortError" || seq !== requestSeq) return;
    console.warn("campusroute: route request failed", error);
    setState({ route: { status: "error", data: null, baseline: null, steps: [], error: { kind: error.kind || "server" } }, highlightedStep: null });
  }
}

// --- actions -------------------------------------------------------------

const actions = {
  "reload-map": () => loadMap(),
  retry: () => {
    requestRoute();
    $(".result").focus();
  },
  "allow-stairs": () => {
    setState({ stepFree: false });
    $("#opt-step-free").focus();
  },
  "allow-outdoors": () => {
    setState({ covered: false });
    $("#opt-covered").focus();
  },
  "reopen-all": () => {
    setState({ closed: [] });
    $(".result").focus();
  },
  "use-cuid": () => {
    setState({ cuidStreetAccess: true });
    $("#opt-cuid").focus();
  },
  "show-example": () => {
    setState({ ...EXAMPLE_ROUTE, fromLabel: null, toLabel: null });
    $(".result").focus();
  },
  "reset-options": () => {
    setState({ stepFree: false, covered: false, cuidStreetAccess: false, closed: [] });
    $(".result").focus();
  },
  reopen: ({ tokens }) => {
    const reopen = new Set(tokens.split(","));
    setState({ closed: getState().closed.filter((token) => !reopen.has(token)) });
    focusAfterClosedChange();
  },
  "close-step": ({ step }) => {
    const state = getState();
    const target = state.route.steps[Number(step)];
    if (!target || !state.route.data) return;
    const legs = state.route.data.legs.slice(target.legStart, target.legEnd);
    const tokens = closureTokens(target, legs, state.map);
    setState({ closed: [...new Set([...state.closed, ...tokens])] });
    focusAfterClosedChange();
  },
  highlight: (index) => {
    if (getState().highlightedStep !== index) setState({ highlightedStep: index });
  },
};

// After the list the focused button lived in is rebuilt, keep keyboard users
// near the change: the closed list if it is still shown, else the result.
function focusAfterClosedChange() {
  requestAnimationFrame(() => {
    const title = document.getElementById("closed-title");
    if (title && !title.closest("[hidden]")) {
      title.focus();
    } else {
      $(".result").focus();
    }
  });
}

// --- controls ------------------------------------------------------------

function fieldText(state, which) {
  const label = state[`${which}Label`];
  if (label) return label;
  const id = state[which];
  if (!id) return "";
  const location = state.map && state.map.locationsById.get(id);
  return (location && location.label) || id;
}

// A long directory choice such as "Industrial Engineering & Operations
// Research (Mudd 3F)" drops the floor in brackets, which the search result
// showed as its meta; the field's title keeps the full name. Anything else
// still too long is cut with an ellipsis by the CSS.
function commit(combobox, state, which) {
  const full = fieldText(state, which);
  const bracketed = /^(.+) \(([^()]+)\)$/.exec(full);
  combobox.setCommitted(full.length > 28 && bracketed ? bracketed[1] : full, full);
}

function mountControls() {
  const comboboxes = {};
  for (const which of ["from", "to"]) {
    comboboxes[which] = new PlaceCombobox({
      input: $(`#${which}-input`),
      listbox: $(`#${which}-listbox`),
      getItems: () => searchItems,
      onSelect: (item) => {
        setState({ [which]: item.target, [`${which}Label`]: item.fieldLabel || item.label });
        commit(comboboxes[which], getState(), which);
      },
    });
  }

  $("#places").addEventListener("submit", (event) => event.preventDefault());
  $("#swap").addEventListener("click", () => {
    const { from, to, fromLabel, toLabel } = getState();
    setState({ from: to, to: from, fromLabel: toLabel, toLabel: fromLabel });
  });

  const stepFree = $("#opt-step-free");
  const covered = $("#opt-covered");
  const cuid = $("#opt-cuid");
  stepFree.addEventListener("change", () => setState({ stepFree: stepFree.checked }));
  covered.addEventListener("change", () => setState({ covered: covered.checked }));
  cuid.addEventListener("change", () => setState({ cuidStreetAccess: cuid.checked }));

  const sync = (state) => {
    commit(comboboxes.from, state, "from");
    commit(comboboxes.to, state, "to");
    stepFree.checked = state.stepFree;
    covered.checked = state.covered;
    cuid.checked = state.cuidStreetAccess;
  };
  subscribe((state, previous, changed) => {
    if (changed.some((key) => [...ROUTE_KEYS, "fromLabel", "toLabel", "map"].includes(key))) sync(state);
  });
  sync(getState());
}

// --- start ---------------------------------------------------------------

mountControls();
mountPanel(
  { root: $(".result"), status: $("#status"), summary: $("#summary"), closed: $("#closed"), steps: $("#steps") },
  actions,
);
mountMap($("#map"), {
  onHighlight: (index) => actions.highlight(index),
  onActivate: (index) => {
    const item = document.querySelector(`.step[data-step="${index}"]`);
    if (!item) return;
    item.scrollIntoView({ block: "nearest", behavior: window.matchMedia("(prefers-reduced-motion: reduce)").matches ? "auto" : "smooth" });
    item.focus({ preventScroll: true });
    actions.highlight(index);
  },
});

subscribe((state, previous, changed) => {
  if (!state.map || !changed.some((key) => ROUTE_KEYS.includes(key))) return;
  syncHash();
  requestRoute();
});

window.addEventListener("hashchange", () => applyHash());

loadMap();
