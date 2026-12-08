// The 2.5D map (entry point): stacked floors drawn in SVG from geometry.json. It reads the
// central state (map data, route, steps, highlighted step, closures) and
// reports pointer interaction through the callbacks given to mountMap().

import { closureGroups } from "../closures.js";
import { GROUND_NAMES } from "../format.js";
import { createProjection } from "./projection.js";
import { baseScene, closureMarks, indexFloors, routeScene } from "./scene.js";
import { createView, fitView, panBy, toScreen, zoomAt } from "./view.js";
import { getState, setState, subscribe } from "../state.js";

const SVG = "http://www.w3.org/2000/svg";
const GEOMETRY_URL = "data/geometry.json";

const reducedMotion = window.matchMedia("(prefers-reduced-motion: reduce)");

function svg(tag, attributes = {}, parent = null) {
  const node = document.createElementNS(SVG, tag);
  for (const [name, value] of Object.entries(attributes)) {
    if (value !== undefined && value !== null) node.setAttribute(name, String(value));
  }
  if (parent) parent.append(node);
  return node;
}

const fmt = (n) => Math.round(n * 100) / 100;
const pathData = (points, close = false) =>
  points.length ? `M${points.map((p) => `${fmt(p[0])} ${fmt(p[1])}`).join("L")}${close ? "Z" : ""}` : "";

/**
 * @param {HTMLElement} container
 * @param {{onHighlight: (index: number|null) => void, onActivate: (index: number) => void}} callbacks
 */
export function mountMap(container, callbacks) {
  container.innerHTML = `
    <div class="map-view">
      <svg class="map-svg" role="img" aria-labelledby="map-title map-desc">
        <title id="map-title">Campus map</title>
        <desc id="map-desc">The buildings and floors on the walking route. The step list has the same information.</desc>
        <defs>
          <mask id="route-reveal" maskUnits="userSpaceOnUse"><path class="reveal-path" fill="none" stroke="#fff"/></mask>
        </defs>
        <g class="map-world">
          <g class="layer-ground"></g>
          <g class="layer-buildings"></g>
          <g class="layer-slabs"></g>
          <g class="layer-closed"></g>
          <g class="layer-route"></g>
        </g>
        <g class="map-overlay"></g>
      </svg>
      <div class="map-controls" role="group" aria-label="Map view">
        <button type="button" class="map-button" data-zoom="in" aria-label="Zoom in" title="Zoom in">+</button>
        <button type="button" class="map-button" data-zoom="out" aria-label="Zoom out" title="Zoom out">&minus;</button>
        <button type="button" class="map-button map-button--text" data-zoom="reset">Reset view</button>
      </div>
      <div class="map-message" hidden>
        <p class="map-message-title"></p>
        <p class="map-message-text"></p>
      </div>
    </div>`;

  const root = container.querySelector(".map-view");
  const svgRoot = root.querySelector(".map-svg");
  const desc = root.querySelector("#map-desc");
  const world = root.querySelector(".map-world");
  const layers = {
    ground: root.querySelector(".layer-ground"),
    buildings: root.querySelector(".layer-buildings"),
    slabs: root.querySelector(".layer-slabs"),
    closed: root.querySelector(".layer-closed"),
    route: root.querySelector(".layer-route"),
  };
  const overlay = root.querySelector(".map-overlay");
  const revealPath = root.querySelector(".reveal-path");
  const message = root.querySelector(".map-message");
  revealPath.addEventListener("animationend", () => {
    layers.route.removeAttribute("mask");
    revealPath.classList.remove("is-revealing");
  });

  let geometry = null;
  let projection = null;
  let floorsById = null;
  let base = null;
  let routeView = null; // routeScene() result for the current route
  let chosen = null; // {start, end} markers for chosen places when no route is drawn
  let marks = [];
  let view = createView();
  let userMoved = false; // the person zoomed or panned since the last fit

  const showMessage = (title, text) => {
    message.hidden = false;
    message.querySelector(".map-message-title").textContent = title;
    message.querySelector(".map-message-text").textContent = text;
    svgRoot.style.visibility = "hidden";
    root.querySelector(".map-controls").hidden = true;
  };

  // --- drawing ------------------------------------------------------------

  function drawBase() {
    layers.ground.replaceChildren();
    layers.buildings.replaceChildren();
    for (const building of base.buildings) {
      svg("path", { class: "footprint", d: pathData(building.footprint, true) }, layers.ground);
    }
    if (base.street.length) svg("path", { class: "street", d: pathData(base.street) }, layers.ground);
    if (base.campus) svg("path", { class: "campus-ground", d: pathData(base.campus.points, true) }, layers.ground);
    for (const points of base.paths) svg("path", { class: "outdoor-path", d: pathData(points) }, layers.ground);

    for (const building of base.buildings) {
      const group = svg("g", { class: "building", "data-building": building.id }, layers.buildings);
      for (const [low, high] of building.pillars) svg("path", { class: "pillar", d: pathData([low, high]) }, group);
      for (const ghost of building.ghosts) {
        const className = ghost.below ? "ghost-floor ghost-floor--below" : "ghost-floor";
        svg("path", { class: className, d: pathData(ghost.points, true) }, group);
      }
    }
  }

  function drawRoute(animate) {
    layers.slabs.replaceChildren();
    layers.route.replaceChildren();
    layers.route.removeAttribute("mask");
    if (!routeView) return;

    for (const floor of routeView.floors) {
      const group = svg("g", { class: "slab", "data-floor": floor.id }, layers.slabs);
      svg("path", { class: "slab-fill", d: pathData(floor.points, true) }, group);
      for (const line of floor.corridors) svg("path", { class: "slab-corridor", d: pathData(line) }, group);
    }

    const casing = svg("g", { class: "route-casing" }, layers.route);
    const color = svg("g", { class: "route-color" }, layers.route);
    const hits = svg("g", { class: "route-hits" }, layers.route);
    for (const leg of routeView.legs) {
      const d = pathData(leg.points);
      const classes = ["leg", `leg--${leg.kind}`];
      if (leg.dashed) classes.push("leg--dashed");
      if (leg.vertical) classes.push("leg--vertical");
      const shared = { d, "data-step": leg.step };
      svg("path", { ...shared, class: classes.join(" ") }, casing);
      svg("path", { ...shared, class: classes.join(" ") }, color);
      svg("path", { ...shared, class: "leg-hit" }, hits);
    }
    applyHighlight(getState().highlightedStep);

    if (animate && !reducedMotion.matches && routeView.fullPath.length > 1) {
      revealPath.setAttribute("d", pathData(routeView.fullPath));
      revealPath.setAttribute("pathLength", "1");
      revealPath.classList.remove("is-revealing");
      // Restart the animation on the next frame so the class change registers.
      requestAnimationFrame(() => {
        layers.route.setAttribute("mask", "url(#route-reveal)");
        revealPath.classList.add("is-revealing");
      });
    }
  }

  function drawClosures() {
    layers.closed.replaceChildren();
    for (const mark of marks) {
      if (mark.kind === "shaft") svg("path", { class: "closed-shaft", d: pathData([mark.from, mark.to]) }, layers.closed);
    }
  }

  // Labels and markers keep a constant screen size, so they live outside the
  // scaled world group and are placed with the view transform.
  function drawOverlay() {
    overlay.replaceChildren();
    if (!base) return;
    const label = (point, text, className, dy = 0) => {
      const [x, y] = toScreen(view, point);
      const node = svg("text", { x: fmt(x), y: fmt(y + dy), class: className }, overlay);
      node.textContent = text;
      return node;
    };

    if (base.streetLabel) label(base.streetLabel.at, base.streetLabel.text, "label label--street", 16);
    if (base.campus) label(base.campus.label.at, base.campus.label.text, "label label--ground", -6);
    for (const building of base.buildings) label(building.label.at, building.label.text, "label label--building", -14);

    if (routeView) {
      for (const floor of routeView.floors) {
        const text = floor.ground ? `${floor.label}, ${GROUND_NAMES[floor.ground]}` : floor.label;
        label(floor.labelAt, text, "label label--floor", 4).setAttribute("text-anchor", "end");
      }
    }

    for (const mark of marks) {
      const [x, y] = toScreen(view, mark.at);
      const group = svg("g", { class: "closed-mark", transform: `translate(${fmt(x)} ${fmt(y)})` }, overlay);
      svg("title", {}, group).textContent = `Closed: ${mark.label}`;
      svg("circle", { r: 9 }, group);
      svg("path", { d: "M-4 -4L4 4M4 -4L-4 4" }, group);
    }

    // Without a drawn route, still mark whichever ends have been chosen.
    const ends = routeView || chosen;
    if (ends) {
      for (const [end, className] of [[ends.start, "endpoint endpoint--start"], [ends.end, "endpoint endpoint--end"]]) {
        if (!end) continue;
        const [x, y] = toScreen(view, end.at);
        svg("circle", { cx: fmt(x), cy: fmt(y), r: 7, class: className }, overlay);
        label(end.at, end.text, "label label--endpoint", -14);
      }
    }
  }

  function applyView() {
    world.setAttribute("transform", `translate(${fmt(view.tx)} ${fmt(view.ty)}) scale(${view.k})`);
    revealPath.setAttribute("stroke-width", String(60 / view.k));
    drawOverlay();
  }

  function fit() {
    const box = (routeView && routeView.bounds) || (base && base.bounds);
    const { width, height } = svgRoot.getBoundingClientRect();
    // Floor labels hang off the left edge of their slabs; "4F, campus level"
    // needs more room than the padding gives.
    const labelRoom = routeView && routeView.floors.some((floor) => floor.ground) ? 72 : 0;
    view = fitView(box, width - labelRoom, height, width < 500 ? 32 : 64);
    view = { ...view, tx: view.tx + labelRoom };
    userMoved = false;
    applyView();
  }

  function applyHighlight(index) {
    const active = index !== null && index !== undefined;
    layers.route.classList.toggle("has-active", active);
    for (const path of layers.route.querySelectorAll("[data-step]")) {
      path.classList.toggle("is-active", active && Number(path.dataset.step) === index);
    }
  }

  // --- state ---------------------------------------------------------------

  function updateRoute(state, animate) {
    if (!geometry) return;
    const { route } = state;
    routeView = route.data && route.status === "ok"
      ? routeScene(geometry, projection, route.data, route.steps, floorsById, depthOf)
      : null;
    desc.textContent = routeView && route.data
      ? `Route from ${routeView.start?.text ?? route.data.from} to ${routeView.end?.text ?? route.data.to}, drawn on the buildings and floors it uses. The step list has the same information.`
      : "The four buildings and the outdoor paths between them. Choose a start and a destination to see a route.";
    chosen = null;
    if (!routeView && state.map && (state.from || state.to)) {
      const endpoint = (id) => {
        const placed = id && geometry.nodes[id];
        if (!placed) return null;
        const location = state.map.locationsById.get(id);
        return { at: projection.project(placed.xy, placed.z), text: (location && location.label) || id };
      };
      chosen = { start: endpoint(state.from), end: endpoint(state.to) };
    }
    drawRoute(animate);
    fit();
  }

  function updateClosures(state) {
    if (!geometry || !state.map) return;
    marks = closureMarks(geometry, projection, closureGroups(state.closed, state.map));
    drawClosures();
    drawOverlay();
  }

  let depthOf = () => 0;

  function start(state) {
    const display = geometry.display || {};
    const allFloors = geometry.buildings.flatMap((b) => b.floors.map((f) => f.elevation_m));
    projection = createProjection({
      streetAxisDeg: geometry.plane.street_axis_deg,
      metersPerPx: geometry.plane.meters_per_px,
      yawDeg: display.view_yaw_deg ?? -24,
      pitchDeg: display.view_pitch_deg ?? 38,
      exaggeration: display.vertical_exaggeration ?? 1.5,
      baseElevation: Math.min(display.ground_elevation_m ?? 32, ...allFloors),
    });
    floorsById = indexFloors(geometry);
    const floorGrounds = new Map();
    for (const building of geometry.buildings) {
      for (const floor of building.floors) if (floor.ground) floorGrounds.set(floor.id, floor.ground);
    }
    base = baseScene(geometry, projection, state.map);
    const depths = new Map(base.buildings.map((b) => [b.id, b.depth]));
    depthOf = (id) => depths.get(id) ?? 0;
    drawBase();
    updateClosures(state);
    updateRoute(state, true);
    // start() can run inside a store notification; publish after it ends.
    queueMicrotask(() => setState({ floorGrounds }));
  }

  subscribe((state, previous, changed) => {
    if (!geometry) return;
    if (!base && state.map) {
      start(state);
      return;
    }
    if (changed.includes("route")) {
      const settled = state.route.status !== "loading";
      if (settled) updateRoute(state, state.route.data !== previous.route.data);
    }
    if (changed.includes("closed") || changed.includes("map")) updateClosures(state);
    if (changed.includes("highlightedStep")) applyHighlight(state.highlightedStep);
  });

  // --- interaction ---------------------------------------------------------

  let drag = null;
  let suppressClick = false;

  svgRoot.addEventListener("pointerdown", (event) => {
    if (event.button !== 0) return;
    drag = { id: event.pointerId, x: event.clientX, y: event.clientY, moved: false };
  });
  svgRoot.addEventListener("pointermove", (event) => {
    if (!drag || drag.id !== event.pointerId) return;
    const dx = event.clientX - drag.x;
    const dy = event.clientY - drag.y;
    if (!drag.moved && Math.hypot(dx, dy) < 4) return;
    if (!drag.moved) {
      drag.moved = true;
      svgRoot.setPointerCapture(event.pointerId);
      root.classList.add("is-panning");
    }
    drag.x = event.clientX;
    drag.y = event.clientY;
    view = panBy(view, dx, dy);
    userMoved = true;
    applyView();
  });
  const endDrag = (event) => {
    if (!drag || drag.id !== event.pointerId) return;
    suppressClick = drag.moved;
    drag = null;
    root.classList.remove("is-panning");
  };
  svgRoot.addEventListener("pointerup", endDrag);
  svgRoot.addEventListener("pointercancel", endDrag);

  svgRoot.addEventListener(
    "wheel",
    (event) => {
      event.preventDefault();
      const rect = svgRoot.getBoundingClientRect();
      const factor = Math.exp(-event.deltaY * (event.ctrlKey ? 0.01 : 0.0015));
      view = zoomAt(view, factor, event.clientX - rect.left, event.clientY - rect.top);
      userMoved = true;
      applyView();
    },
    { passive: false },
  );

  root.querySelector(".map-controls").addEventListener("click", (event) => {
    const button = event.target.closest("[data-zoom]");
    if (!button) return;
    const { width, height } = svgRoot.getBoundingClientRect();
    if (button.dataset.zoom === "reset") {
      fit();
      return;
    }
    view = zoomAt(view, button.dataset.zoom === "in" ? 1.4 : 1 / 1.4, width / 2, height / 2);
    userMoved = true;
    applyView();
  });

  layers.route.addEventListener("pointerover", (event) => {
    const target = event.target.closest(".leg-hit");
    if (target && !drag) callbacks.onHighlight(Number(target.dataset.step));
  });
  layers.route.addEventListener("pointerout", (event) => {
    const target = event.target.closest(".leg-hit");
    const next = event.relatedTarget && event.relatedTarget.closest && event.relatedTarget.closest(".leg-hit");
    if (target && !next) callbacks.onHighlight(null);
  });
  layers.route.addEventListener("click", (event) => {
    if (suppressClick) {
      suppressClick = false;
      return;
    }
    const target = event.target.closest(".leg-hit");
    if (target) callbacks.onActivate(Number(target.dataset.step));
  });

  new ResizeObserver(() => {
    if (!base) return;
    if (userMoved) applyView();
    else fit();
  }).observe(svgRoot);

  // --- load ----------------------------------------------------------------

  fetch(GEOMETRY_URL, { headers: { Accept: "application/json" } })
    .then((response) => {
      if (!response.ok) throw new Error(`HTTP ${response.status}`);
      return response.json();
    })
    .then((data) => {
      geometry = data;
      const state = getState();
      if (state.map) start(state);
    })
    .catch((error) => {
      console.warn("campusroute: map geometry unavailable", error);
      showMessage(
        "The map needs its geometry file",
        "Run python3 scripts/build_web_data.py from the project folder, then reload this page. Routes and steps still work without it.",
      );
    });
}
