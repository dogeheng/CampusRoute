// Left panel rendering: status messages, summary, closed list, and steps.
// It only reads state and calls the actions passed to mountPanel().

import { formatDistance, formatDuration, floorName, levelName, plural } from "./format.js";
import { groupSections, levelChanges } from "./steps.js";
import { subscribe, getState } from "./state.js";

const el = (tag, className, text) => {
  const node = document.createElement(tag);
  if (className) node.className = className;
  if (text !== undefined) node.textContent = text;
  return node;
};

const button = (label, action, className = "button", extra = {}) => {
  const node = el("button", className, label);
  node.type = "button";
  node.dataset.action = action;
  for (const [key, value] of Object.entries(extra)) node.dataset[key] = value;
  return node;
};

// --- closed connections, grouped by location pair -------------------------

const KIND_NAMES = {
  elevator: "Elevator",
  stairs: "Stairs",
  passage: "Passage",
  ramp: "Ramp",
  corridor: "Corridor",
  outdoor_path: "Outdoor path",
};

/** Groups closed ids by the unordered pair of locations they join. */
export function closedGroups(closedIds, map) {
  const groups = new Map();
  for (const id of closedIds) {
    const connection = map.connectionsById.get(id);
    if (!connection) continue;
    const key = [connection.from, connection.to].sort().join("\u0000");
    if (!groups.has(key)) groups.set(key, { key, ids: [], connection });
    groups.get(key).ids.push(id);
  }
  return [...groups.values()].map((group) => ({ ...group, label: closedLabel(group.connection, map) }));
}

function closedLabel(connection, map) {
  const from = map.locationsById.get(connection.from);
  const to = map.locationsById.get(connection.to);
  const kind = KIND_NAMES[connection.kind] || "Connection";
  if (!from || !to) return kind;
  if (from.building === to.building && from.building !== "Outdoors") {
    return `${kind} between ${from.building} ${levelName(from.floor_label)} and ${levelName(to.floor_label)}`;
  }
  return `${kind} between ${floorName(from.building, from.floor_label)} and ${floorName(to.building, to.floor_label)}`;
}

// --- status messages -----------------------------------------------------

function describeConstraints(state) {
  const filters = [];
  if (state.stepFree) filters.push("avoiding stairs");
  if (state.covered) filters.push("staying under cover");
  let text = filters.length ? ` while ${filters.join(" and ")}` : "";
  if (state.closed.length) {
    const count = closedGroups(state.closed, state.map).length;
    text += `${filters.length ? "," : ""} with ${plural(count, "closure")} in place`;
  }
  return text;
}

function remedy(state) {
  const hints = [];
  if (state.stepFree || state.covered) hints.push("turn off an option");
  if (state.closed.length) hints.push("reopen a closure");
  const text = `${hints.join(" or ")} to find a route.`;
  return text.charAt(0).toUpperCase() + text.slice(1);
}

function placeLabel(state, id) {
  const location = state.map && state.map.locationsById.get(id);
  return (location && location.label) || id;
}

function statusContent(state) {
  if (state.mapStatus === "loading") {
    return { title: "Loading the campus map" };
  }
  if (state.mapStatus === "error") {
    return {
      tone: "error",
      title: "Can't load the campus map",
      text: "The page couldn't get map data from campusroute_server. Check that the server is running, then try again.",
      actions: [button("Try again", "reload-map")],
    };
  }

  const { route } = state;
  switch (route.status) {
    case "idle":
      return {
        title: "Where are you going?",
        text: "Choose a start and a destination to see the walking route, floor by floor.",
      };
    case "loading":
      return { title: "Finding a route" };
    case "same":
      return {
        title: "Start and destination are the same place",
        text: "Choose a different destination to see a route.",
      };
    case "no_route": {
      const constraints = describeConstraints(state);
      const actions = [];
      if (state.stepFree) actions.push(button("Allow stairs", "allow-stairs"));
      if (state.covered) actions.push(button("Allow outdoor sections", "allow-outdoors"));
      if (state.closed.length) actions.push(button("Reopen all", "reopen-all"));
      const between = `${placeLabel(state, state.from)} and ${placeLabel(state, state.to)}`;
      return {
        tone: "error",
        title: "No route with these settings",
        text: constraints
          ? `Nothing connects ${between}${constraints}. ${remedy(state)}`
          : `The map data has no walkable connection between ${between} yet.`,
        actions,
      };
    }
    case "error":
      return errorContent(route.error);
    default:
      return null;
  }
}

function errorContent(error) {
  switch (error && error.kind) {
    case "unknown_node":
      return {
        tone: "error",
        title: "A place in this link isn't on the map",
        text: "The start or destination may have been renamed in the map data. Choose them again.",
      };
    case "invalid_request":
      return {
        tone: "error",
        title: "The route request wasn't accepted",
        text: "One of the options or closures doesn't match the map data. Reset them and try again.",
        actions: [button("Reset options", "reset-options")],
      };
    case "network":
      return {
        tone: "error",
        title: "Can't reach the route server",
        text: "The connection to campusroute_server was lost. Check that it is still running, then try again.",
        actions: [button("Try again", "retry")],
      };
    default:
      return {
        tone: "error",
        title: "The server couldn't plan this route",
        text: "Try again. If it keeps failing, restart campusroute_server and reload the page.",
        actions: [button("Try again", "retry")],
      };
  }
}

// --- rendering -----------------------------------------------------------

function renderStatus(container, state) {
  const content = statusContent(state);
  container.replaceChildren();
  container.className = `status${content && content.tone ? ` status--${content.tone}` : ""}`;
  if (!content) return;
  container.append(el("p", "status-title", content.title));
  if (content.text) container.append(el("p", "status-text", content.text));
  if (content.actions && content.actions.length) {
    const actions = el("div", "status-actions");
    actions.append(...content.actions);
    container.append(actions);
  }
}

function renderSummary(container, state) {
  const { route } = state;
  const shown = route.data && (route.status === "ok" || route.status === "loading");
  container.hidden = !shown;
  container.replaceChildren();
  if (!shown) return;
  container.classList.toggle("is-stale", route.status === "loading");

  const data = route.data;
  container.append(el("p", "summary-time", formatDuration(data.total_time_s)));
  const facts = [];
  const distance = formatDistance(data.total_distance_m);
  if (distance) facts.push(distance);
  const changes = levelChanges(route.steps);
  facts.push(changes === 0 ? "no level changes" : plural(changes, "level change"));
  container.append(el("p", "summary-facts", facts.join(", ")));

  const baseline = route.baseline;
  if (baseline && baseline.status === "ok") {
    const extra = Math.round(data.total_time_s - baseline.total_time_s);
    if (extra > 0) {
      const line = el("p", "summary-delta");
      line.append(el("strong", "", formatDuration(extra)), " longer than the fastest route");
      container.append(line);
    }
  }
}

function renderClosed(container, state) {
  const groups = state.map ? closedGroups(state.closed, state.map) : [];
  container.hidden = groups.length === 0;
  container.replaceChildren();
  if (!groups.length) return;

  const head = el("div", "closed-head");
  const title = el("h3", "closed-title", "Closed");
  title.id = "closed-title";
  title.tabIndex = -1;
  head.append(title, button("Reopen all", "reopen-all", "link-button"));
  const list = el("ul", "closed-list");
  list.setAttribute("aria-labelledby", "closed-title");
  for (const group of groups) {
    const item = el("li", "closed-item");
    item.append(
      el("span", "", group.label),
      button("Reopen", "reopen", "link-button", { ids: group.ids.join(",") }),
    );
    item.lastChild.setAttribute("aria-label", `Reopen: ${group.label}`);
    list.append(item);
  }
  container.append(head, list);
}

function renderSteps(container, state) {
  container.replaceChildren();
  const { route } = state;
  if (!route.data || !(route.status === "ok" || route.status === "loading")) return;
  container.classList.toggle("is-stale", route.status === "loading");

  const steps = route.steps;
  for (const section of groupSections(steps)) {
    const block = el("section", "section");
    const heading = el("h3", "section-title", section.title);
    heading.id = `section-${section.steps[0].index}`;
    const list = el("ol", "step-list");
    list.setAttribute("aria-labelledby", heading.id);
    for (const step of section.steps) {
      const item = el("li", `step step--${step.kind}`);
      if (step.index === 0) item.classList.add("step--first");
      if (step.index === steps.length - 1) item.classList.add("step--last");
      item.tabIndex = 0;
      item.dataset.step = String(step.index);
      item.append(el("p", "step-text", step.text));

      const meta = el("div", "step-meta");
      meta.append(el("span", "", formatDuration(step.time_s)));
      const distance = formatDistance(step.distance_m);
      if (distance && step.kind !== "elevator") meta.append(el("span", "", distance));
      if (step.kind === "outdoors") meta.append(el("span", "tag", "Outdoors"));
      if (step.closable) {
        const close = button("Mark closed", "close-step", "link-button step-close", { step: String(step.index) });
        close.setAttribute("aria-label", `Mark closed: ${step.text}`);
        meta.append(close);
      }
      item.append(meta);
      list.append(item);
    }
    block.append(heading, list);
    container.append(block);
  }
  syncHighlight(container, state.highlightedStep);
}

function syncHighlight(container, index) {
  for (const item of container.querySelectorAll(".step")) {
    item.classList.toggle("is-highlighted", Number(item.dataset.step) === index);
  }
}

/**
 * @param {object} elements  {status, summary, closed, steps}
 * @param {object} actions   handlers keyed by data-action name
 */
export function mountPanel(elements, actions) {
  const render = (state, changed) => {
    const all = !changed;
    const routeChanged = all || changed.includes("route");
    if (all || routeChanged || changed.some((key) => ["mapStatus", "closed", "stepFree", "covered"].includes(key))) {
      renderStatus(elements.status, state);
    }
    if (routeChanged) {
      renderSummary(elements.summary, state);
      renderSteps(elements.steps, state);
    }
    if (all || changed.includes("closed") || changed.includes("map")) {
      renderClosed(elements.closed, state);
    }
    if (!routeChanged && changed && changed.includes("highlightedStep")) {
      syncHighlight(elements.steps, state.highlightedStep);
    }
  };

  subscribe((state, previous, changed) => render(state, changed));
  render(getState(), null);

  const root = elements.root;
  root.addEventListener("click", (event) => {
    const target = event.target.closest("[data-action]");
    if (!target || !root.contains(target)) return;
    const handler = actions[target.dataset.action];
    if (handler) handler(target.dataset);
  });

  const highlightFrom = (event) => {
    const step = event.target.closest(".step");
    actions.highlight(step ? Number(step.dataset.step) : null);
  };
  elements.steps.addEventListener("mouseover", highlightFrom);
  elements.steps.addEventListener("focusin", highlightFrom);
  elements.steps.addEventListener("mouseleave", () => {
    const focused = document.activeElement && document.activeElement.closest(".step");
    actions.highlight(focused && elements.steps.contains(focused) ? Number(focused.dataset.step) : null);
  });
  elements.steps.addEventListener("focusout", (event) => {
    if (!event.relatedTarget || !elements.steps.contains(event.relatedTarget)) actions.highlight(null);
  });
}
