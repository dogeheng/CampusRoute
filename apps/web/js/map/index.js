// The 2.5D map (entry point): stacked floors drawn in SVG from geometry.json. It reads the
// central state (map data, route, steps, highlighted step, closures) and
// reports pointer interaction through the callbacks given to mountMap().

import { closureGroups } from "../closures.js";
import { GROUND_NAMES } from "../format.js";
import { createProjection } from "./projection.js";
import { baseScene, closureMarks, indexFloors, routeScene } from "./scene.js";
import { convexHull, placeLabels, pointInPolygon, shorten } from "./labels.js";
import { createView, fitScreen, panBy, toScreen, zoomAt } from "./view.js";
import { getState, setState, subscribe } from "../state.js";

const SVG = "http://www.w3.org/2000/svg";
const GEOMETRY_URL = "data/geometry.json";
// A fitted view never zooms in further than this, so a short route keeps
// enough of its building around it.
const MAX_FIT_SCALE = 6;

// Font size and weight must match the label classes in app.css; the width
// of each label is measured with them.
const LABEL_STYLES = {
  endpoint: { size: 12, weight: 700, className: "label label--endpoint" },
  floor: { size: 12, weight: 600, className: "label label--floor" },
  building: { size: 13, weight: 700, className: "label label--building" },
  ground: { size: 12, weight: 400, spacing: 0.04, className: "label label--ground" },
};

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
  const groundFaces = { campus: null }; // the grey <path>s, hidden while lit
  let streetLine = null;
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
    streetLine = base.street.length ? svg("path", { class: "street", d: pathData(base.street) }, layers.ground) : null;
    groundFaces.campus = base.campus
      ? svg("path", { class: "campus-ground", d: pathData(base.campus.points, true) }, layers.ground)
      : null;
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

    // A ground the route walks on is drawn as a route slab too. An entry
    // floor on that ground is the same level, so its shape joins the ground's
    // fill, which is made translucent once as a whole (.slab-merge): one
    // surface, one colour, no darker overlap. The floor itself keeps only a
    // faint outline and its corridors (.slab--on-ground). Floors below a
    // ground are drawn before it, the rest after it.
    const drawn = new Set();
    const drawFloor = (floor) => {
      drawn.add(floor);
      const onGround = floor.ground && routeView.grounds.has(floor.ground);
      const group = svg("g", { class: onGround ? "slab slab--on-ground" : "slab", "data-floor": floor.id }, layers.slabs);
      svg("path", { class: "slab-fill", d: pathData(floor.points, true) }, group);
      for (const line of floor.corridors) svg("path", { class: "slab-corridor", d: pathData(line) }, group);
    };
    for (const lit of [...routeView.litGrounds].sort((a, b) => a.z - b.z)) {
      for (const floor of routeView.floors) {
        if (!drawn.has(floor) && floor.ground !== lit.ground && floor.z < lit.z) drawFloor(floor);
      }
      const group = svg("g", { class: "slab slab--ground", "data-ground": lit.ground }, layers.slabs);
      const merge = svg("g", { class: "slab-merge" }, group);
      svg("path", { class: "slab-merge-face", d: pathData(lit.points, true) }, merge);
      for (const floor of routeView.floors) {
        if (floor.ground === lit.ground) {
          svg("path", { class: "slab-merge-face", d: pathData(floor.points, true) }, merge);
        }
      }
      svg("path", { class: "slab-outline", d: pathData(lit.points, true) }, group);
    }
    for (const floor of routeView.floors) if (!drawn.has(floor)) drawFloor(floor);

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

  // --- labels -------------------------------------------------------------

  const measure = document.createElement("canvas").getContext("2d");
  const widths = new Map();
  const textWidth = (text, kind) => {
    const style = LABEL_STYLES[kind];
    const key = `${kind}\u0000${text}`;
    if (!widths.has(key)) {
      measure.font = `${style.weight} ${style.size}px Overpass, system-ui, sans-serif`;
      widths.set(key, measure.measureText(text).width + (style.spacing ?? 0) * style.size * text.length);
    }
    return widths.get(key);
  };
  // Widths measured before the web font arrived are too small; measure again.
  document.fonts?.ready.then(() => {
    widths.clear();
    scheduleOverlay();
  });

  const floorText = (floor) => (floor.ground ? `${floor.label}, ${GROUND_NAMES[floor.ground]}` : floor.label);
  const ends = () => {
    const source = routeView || chosen; // without a drawn route, still mark the chosen ends
    return source ? [[source.start, "start"], [source.end, "end"]].filter(([end]) => end) : [];
  };

  // Every label the map may show, with its candidate positions at the
  // current view, in the form placeLabels() takes.
  function labelRequests() {
    const requests = [];
    const add = (id, kind, text, priority, candidates, extra = {}) => {
      const shown = kind === "endpoint" ? shorten(text) : text;
      requests.push({
        id, kind, text: shown, full: text, priority, candidates,
        width: textWidth(shown, kind), size: LABEL_STYLES[kind].size, ...extra,
      });
    };

    for (const [end, which] of ends()) {
      const [x, y] = toScreen(view, end.at);
      add(`end-${which}`, "endpoint", end.text, 0, [
        { x, y: y - 14, anchor: "middle" },
        { x, y: y + 24, anchor: "middle" },
        { x: x + 13, y: y + 4, anchor: "start" },
        { x: x - 13, y: y + 4, anchor: "end" },
      ], { required: true });
    }

    for (const floor of routeView ? routeView.floors : []) {
      const [lx, ly] = toScreen(view, floor.labelAt);
      const [rx, ry] = toScreen(view, floor.labelAtRight);
      add(`floor-${floor.id}`, "floor", floorText(floor), 1, [
        { x: lx - 6, y: ly + 4, anchor: "end" },
        { x: lx - 6, y: ly - 9, anchor: "end" },
        { x: lx - 6, y: ly + 17, anchor: "end" },
        { x: rx + 6, y: ry + 4, anchor: "start" },
        { x: lx - 6, y: ly - 22, anchor: "end" },
        { x: lx - 6, y: ly + 30, anchor: "end" },
        { x: rx + 6, y: ry - 9, anchor: "start" },
        { x: rx + 6, y: ry + 17, anchor: "start" },
      ]);
    }

    for (const building of base.buildings) {
      const [x, y] = toScreen(view, building.label.at);
      const roofTop = Math.min(...building.roof.map((point) => toScreen(view, point)[1]));
      add(`building-${building.id}`, "building", building.label.text, 2, [
        { x, y: y - 14, anchor: "middle" },
        { x, y: roofTop - 8, anchor: "middle" },
        { x, y: roofTop - 26, anchor: "middle" },
        { x, y: roofTop - 44, anchor: "middle" },
      ], { avoidAreas: true });
    }

    const { width, height } = svgRoot.getBoundingClientRect();
    const onScreen = ([x, y]) => x >= 0 && y >= 0 && x <= width && y <= height;

    // A ground the route crosses is named like a route floor, and its name
    // may also sit inside the highlighted face, next to the route's outdoor
    // legs there (placeLabels keeps it off the line itself). These positions
    // come first.
    const crossed = (ground) => Boolean(routeView && routeView.grounds.has(ground));
    const groundPriority = (ground) => (crossed(ground) ? 1 : 3);
    const groundExtra = (ground) => ({
      avoidAreas: true,
      className: crossed(ground) ? "label label--ground label--crossed" : undefined,
    });
    const faceCandidates = (ground, face, text, centreline = []) => {
      if (!crossed(ground) || !face) return [];
      const lit = routeView.litGrounds.find((item) => item.ground === ground);
      const polygon = (lit ? lit.points : face).map((point) => toScreen(view, point));
      const half = textWidth(text, "ground") / 2;
      const samples = [];
      for (const points of routeView.groundPaths[ground]) {
        const screen = points.map((point) => toScreen(view, point));
        for (let i = 0; i < screen.length; i += 1) {
          samples.push(screen[i]);
          if (i > 0) samples.push([(screen[i - 1][0] + screen[i][0]) / 2, (screen[i - 1][1] + screen[i][1]) / 2]);
        }
      }
      const candidates = [];
      for (const [x, y] of samples) {
        for (const candidate of [
          { x, y: y - 12, anchor: "middle", centre: [x, y - 16] },
          { x, y: y + 22, anchor: "middle", centre: [x, y + 18] },
          { x: x + 14, y: y + 4, anchor: "start", centre: [x + 14 + half, y] },
          { x: x - 14, y: y + 4, anchor: "end", centre: [x - 14 - half, y] },
        ]) {
          if (!onScreen(candidate.centre) || !pointInPolygon(candidate.centre[0], candidate.centre[1], polygon)) continue;
          candidates.push({ x: candidate.x, y: candidate.y, anchor: candidate.anchor, overBuildings: true });
        }
      }
      // Then along the middle of the face (the street's own line), where
      // the name sits inside the lit band.
      for (let i = 1; i < centreline.length; i += 1) {
        for (const share of [0.25, 0.5, 0.75]) {
          const [ax, ay] = toScreen(view, centreline[i - 1]);
          const [bx, by] = toScreen(view, centreline[i]);
          const x = ax + (bx - ax) * share;
          const y = ay + (by - ay) * share;
          if (onScreen([x, y]) && pointInPolygon(x, y, polygon)) candidates.push({ x, y: y + 4, anchor: "middle", overBuildings: true });
        }
      }
      return candidates;
    };

    // The street name sits just under the street line at one of its two
    // ends, and only while that end is on screen; it never slides along the
    // street, where it would read as naming a campus path.
    if (base.streetLabel && base.street.length >= 2) {
      const west = toScreen(view, base.street[0]);
      const east = toScreen(view, base.streetLabel.at);
      const text = base.streetLabel.text;
      const candidates = faceCandidates("street", base.streetBand && base.streetBand.points, text, base.street);
      if (onScreen(east)) candidates.push({ x: east[0], y: east[1] + 16, anchor: "end" });
      if (onScreen(west)) candidates.push({ x: west[0], y: west[1] + 16, anchor: "start" });
      if (candidates.length) add("street", "ground", text, groundPriority("street"), candidates, groundExtra("street"));
    }
    // "Campus level" sits on the campus edge, on a stretch no building hides;
    // failing that, just outside the platform's west corner, where it may
    // overlap a building's outline but not the route. Never at the east
    // corner: that is where the street name goes.
    if (base.campus) {
      const [west, east] = base.campus.label.edge.map((point) => toScreen(view, point));
      const candidates = faceCandidates("campus", base.campus.points, base.campus.label.text);
      for (let share = 0.02; share < 1; share += 0.04) {
        const at = [west[0] + (east[0] - west[0]) * share, west[1] + (east[1] - west[1]) * share];
        if (!onScreen(at)) continue;
        const anchor = share < 0.1 ? "start" : share > 0.9 ? "end" : "middle";
        candidates.push({ x: at[0], y: at[1] - 5, anchor });
      }
      if (onScreen(west)) {
        candidates.push({ x: west[0] - 6, y: west[1] + 4, anchor: "end", overBuildings: true });
        candidates.push({ x: west[0] - 6, y: west[1] + 17, anchor: "end", overBuildings: true });
        candidates.push({ x: west[0], y: west[1] + 17, anchor: "start", overBuildings: true });
      }
      if (candidates.length) {
        add("campus", "ground", base.campus.label.text, groundPriority("campus"), candidates,
          { ...groundExtra("campus"), avoidBuildings: true });
      }
    }
    return requests;
  }

  // Labels and markers keep a constant screen size, so they live outside the
  // scaled world group and are placed with the view transform.
  function drawOverlay() {
    overlay.replaceChildren();
    if (!base) return;
    const { width, height } = svgRoot.getBoundingClientRect();

    const boxes = [];
    for (const mark of marks) {
      const [x, y] = toScreen(view, mark.at);
      boxes.push({ x0: x - 11, y0: y - 11, x1: x + 11, y1: y + 11 });
      const group = svg("g", { class: "closed-mark", transform: `translate(${fmt(x)} ${fmt(y)})` }, overlay);
      svg("title", {}, group).textContent = `Closed: ${mark.label}`;
      svg("circle", { r: 9 }, group);
      svg("path", { d: "M-4 -4L4 4M4 -4L-4 4" }, group);
    }
    for (const [end, which] of ends()) {
      const [x, y] = toScreen(view, end.at);
      boxes.push({ x0: x - 10, y0: y - 10, x1: x + 10, y1: y + 10 });
      svg("circle", { cx: fmt(x), cy: fmt(y), r: 7, class: `endpoint endpoint--${which}` }, overlay);
    }

    const lines = [];
    const areas = [];
    if (routeView) {
      for (const leg of routeView.legs) {
        const points = leg.points.map((point) => toScreen(view, point));
        for (let i = 1; i < points.length; i += 1) lines.push([points[i - 1], points[i]]);
      }
      for (const floor of routeView.floors) areas.push(floor.points.map((point) => toScreen(view, point)));
    }

    const buildings = base.buildings.map((building) =>
      convexHull([...building.footprint, ...building.pillars.map(([, high]) => high)].map((point) => toScreen(view, point))));

    const requests = labelRequests();
    const placed = placeLabels(requests, { width, height, lines, boxes, areas, buildings });
    for (const request of requests) {
      const at = placed.get(request.id);
      if (!at) continue;
      const node = svg("text", {
        x: fmt(at.x), y: fmt(at.y), "text-anchor": at.anchor, class: request.className ?? LABEL_STYLES[request.kind].className,
      }, overlay);
      if (request.text !== request.full) svg("title", {}, node).textContent = request.full;
      node.append(request.text);
    }
  }

  // Panning and zooming fire many events a frame; lay the labels out once.
  let overlayFrame = 0;
  function scheduleOverlay() {
    if (overlayFrame) return;
    overlayFrame = requestAnimationFrame(() => {
      overlayFrame = 0;
      drawOverlay();
    });
  }

  function applyView() {
    world.setAttribute("transform", `translate(${fmt(view.tx)} ${fmt(view.ty)}) scale(${view.k})`);
    revealPath.setAttribute("stroke-width", String(60 / view.k));
    scheduleOverlay();
  }

  // The route (its line, end markers and labels) or, without one, the four
  // buildings with their names, as large as the map allows.
  function fit() {
    const { width, height } = svgRoot.getBoundingClientRect();
    if (!base || width <= 0 || height <= 0) return;
    const items = [];
    const point = ([x, y], l = 0, r = l, t = l, b = l) => items.push({ x, y, l, r, t, b });
    const endLabel = (end) => {
      const half = textWidth(shorten(end.text), "endpoint") / 2 + 4;
      point(end.at, Math.max(half, 10), Math.max(half, 10), 30, 10);
    };
    const controls = 60; // the zoom buttons in the bottom-right corner
    let padding;
    if (routeView) {
      for (const p of routeView.fullPath) point(p, 8);
      for (const floor of routeView.floors) {
        for (const p of floor.points) point(p);
        // On a narrow map the floor names would shrink the route too much;
        // there they find room on the slab's other side or stay hidden.
        if (width >= 600) point(floor.labelAt, textWidth(floorText(floor), "floor") + 10, 0, 14, 6);
      }
      for (const [end] of ends()) endLabel(end);
      const side = width < 500 ? 12 : 24;
      padding = { top: side, right: side, bottom: Math.max(side, controls), left: side };
    } else {
      for (const building of base.buildings) {
        for (const p of building.footprint) point(p);
        for (const [, high] of building.pillars) point(high);
        const half = textWidth(building.label.text, "building") / 2 + 4;
        point(building.label.at, half, half, 32, 0);
      }
      // Room for "Campus level" outside the platform's west corner.
      if (base.campus) point(base.campus.label.edge[0], textWidth(base.campus.label.text, "ground") + 12, 0, 14, 20);
      for (const [end] of ends()) endLabel(end);
      const x = Math.round(width * 0.07);
      const y = Math.round(height * 0.07);
      padding = { top: y, right: x, bottom: Math.max(y, controls), left: x };
    }
    view = fitScreen(items, width, height, padding, MAX_FIT_SCALE);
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
    // Light up the grounds the route crosses; the rest stay grey.
    for (const [ground, face] of Object.entries(groundFaces)) {
      face?.classList.toggle("is-crossed", Boolean(routeView && routeView.grounds.has(ground)));
    }
    streetLine?.classList.toggle("is-crossed", Boolean(routeView && routeView.grounds.has("street")));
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
