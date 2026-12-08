// Place search: the searchable index and an ARIA combobox (list autocomplete
// with automatic selection of the first match; an empty field lists every
// place by building).

import { floorName } from "./format.js";

const SEARCHABLE_KINDS = new Set(["room", "floor", "outdoor"]);
const MAX_RESULTS = 8;

// Other names people use for the buildings, keyed by the data's building
// value. They only widen matching; results show the usual labels.
const BUILDING_ALIASES = {
  CEPSR: ["Schapiro", "Schapiro Center", "Schapiro CEPSR", "Engineering and Physical Science Research"],
  NW: ["Northwest Corner", "Northwest Corner Building", "NWC"],
  Mudd: ["Seeley W. Mudd", "Mudd Building", "Engineering"],
  Pupin: ["Pupin Hall", "Pupin Physics Laboratories", "Physics"],
};
// Common misspellings matched as if they were aliases.
BUILDING_ALIASES.CEPSR.push("Shapiro");

const aliasesOf = (building) => (BUILDING_ALIASES[building] ?? []).join(" ");

const normalize = (text) =>
  text
    .toLowerCase()
    .normalize("NFKD")
    .replace(/[̀-ͯ]/g, "")
    .replace(/[–—]/g, "-");

// Room numbers in a label or on a sign: "Room 1018", "Davis Auditorium (412)".
const ROOM_NUMBER = /^\d{3,4}[a-z]?$/;
const roomNumbersIn = (text) => normalize(text).split(/[^a-z0-9]+/).filter((word) => ROOM_NUMBER.test(word));

// "4F" -> 4; mezzanines ("10M") and unknown floors -> null.
const floorNumber = (floorLabel) => {
  const match = /^(\d+)F$/i.exec(floorLabel ?? "");
  return match ? Number(match[1]) : null;
};

// CEPSR signs show the last two digits only: "Room label 05 on sign" on 4F
// is room 405.
function signNumber(location) {
  const match = /^Room label (\d+)([a-z]?) on sign$/i.exec(location.label ?? "");
  const floor = floorNumber(location.floor_label);
  if (!match || floor === null) return null;
  return normalize(`${floor}${match[1].padStart(2, "0")}${match[2]}`);
}

/**
 * Searchable items: rooms, floors and outdoor places, plus directory entries
 * that resolve to their floor. Corridor waypoints and other building
 * endpoints are left out. Each item keeps its room numbers (`numbers`) and
 * floor number (`floorNumber`) for room-number matching.
 */
export function buildSearchIndex(map, locationsById) {
  const items = [];
  for (const location of map.locations) {
    if (!SEARCHABLE_KINDS.has(location.kind)) continue;
    const label = location.label || location.id;
    const place = location.kind === "outdoor" ? "Outdoors" : floorName(location.building, location.floor_label);
    const meta = place === label ? "Floor" : place;
    const numbers = location.kind === "room" ? roomNumbersIn(label) : [];
    const sign = location.kind === "room" ? signNumber(location) : null;
    if (sign) numbers.push(sign);
    items.push({
      key: `location:${location.id}`,
      target: location.id,
      label,
      meta,
      kind: location.kind,
      building: location.building,
      floor: location.floor_label ?? "",
      floorNumber: floorNumber(location.floor_label),
      numbers,
      haystack: normalize(
        [label, location.id, location.building, meta, aliasesOf(location.building), sign ?? ""].join(" "),
      ),
    });
  }
  for (const entry of map.directory) {
    const floor = locationsById.get(entry.floor_id);
    if (!floor) continue;
    const place = floorName(floor.building, floor.floor_label);
    const room = entry.room_on_sign ? `, room ${entry.room_on_sign}` : "";
    items.push({
      key: `directory:${entry.floor_id}:${entry.label}:${entry.room_on_sign ?? ""}`,
      target: entry.floor_id,
      label: entry.label,
      meta: `Directory, ${place}${room}`,
      fieldLabel: `${entry.label} (${place})`,
      kind: "directory",
      building: floor.building,
      floor: floor.floor_label ?? "",
      floorNumber: floorNumber(floor.floor_label),
      numbers: entry.room_on_sign ? roomNumbersIn(entry.room_on_sign) : [],
      haystack: normalize(
        [entry.label, entry.room_on_sign ?? "", place, entry.target_building ?? "", aliasesOf(floor.building)].join(" "),
      ),
    });
  }
  return items;
}

// --- query parsing -------------------------------------------------------

/**
 * Query words, with floor phrases folded into one word: "10th floor",
 * "floor 10", "level 10", "10 floor" and "10f" all become "10f".
 */
export function queryTokens(query) {
  const text = normalize(query)
    .replace(/\b(?:floor|level)\s+(\d{1,2})\b/g, "$1f")
    .replace(/\b(\d{1,2})(?:st|nd|rd|th)?\s+(?:floor|level)\b/g, "$1f");
  return text.split(/[\s,]+/).filter(Boolean);
}

// Optimal string alignment distance (Damerau-Levenshtein with adjacent
// transpositions), stopping early once it exceeds `max`.
export function editDistance(a, b, max = Infinity) {
  if (Math.abs(a.length - b.length) > max) return max + 1;
  const rows = [];
  for (let i = 0; i <= a.length; i += 1) {
    rows.push([i]);
    let best = i;
    for (let j = 1; j <= b.length; j += 1) {
      if (i === 0) {
        rows[0][j] = j;
        continue;
      }
      const cost = a[i - 1] === b[j - 1] ? 0 : 1;
      let value = Math.min(rows[i - 1][j] + 1, rows[i][j - 1] + 1, rows[i - 1][j - 1] + cost);
      if (i > 1 && j > 1 && a[i - 1] === b[j - 2] && a[i - 2] === b[j - 1]) {
        value = Math.min(value, rows[i - 2][j - 2] + 1);
      }
      rows[i][j] = value;
      best = Math.min(best, value);
    }
    if (i > 0 && best > max) return max + 1;
  }
  return rows[a.length][b.length];
}

const allowedTypos = (word) => (word.length >= 8 ? 2 : word.length >= 4 ? 1 : 0);

// Words of every haystack, for typo matching; cached per index.
const vocabularies = new WeakMap();
function vocabulary(items) {
  if (!vocabularies.has(items)) {
    const words = new Set();
    for (const item of items) {
      for (const word of item.haystack.split(/[^a-z]+/)) if (word.length >= 3) words.add(word);
    }
    vocabularies.set(items, [...words]);
  }
  return vocabularies.get(items);
}

/**
 * Each query word becomes a list of alternatives that a haystack must
 * contain one of: the word itself, or, for a letters-only word that matches
 * nothing anywhere, the index words within its typo allowance.
 * Returns {terms: [{word, alternatives, typo}]}.
 */
function expandTokens(items, tokens) {
  return tokens.map((word) => {
    if (!/^[a-z]+$/.test(word) || items.some((item) => item.haystack.includes(word))) {
      return { word, alternatives: [word], typo: false };
    }
    const max = allowedTypos(word);
    const near = max ? vocabulary(items).filter((candidate) => editDistance(word, candidate, max) <= max) : [];
    return { word, alternatives: near.length ? near : [word], typo: near.length > 0 };
  });
}

// --- ranking -------------------------------------------------------------

// Lower is better: exact label, then labels where every query word starts a
// word ("room 7" -> "Room 705" before "Room 207"), then the label prefix.
function score(item, terms) {
  const label = normalize(item.label);
  const words = label.split(/[\s,()-]+/);
  if (label === terms.map((term) => term.word).join(" ")) return 0;
  const misses = terms.filter((term) => !term.alternatives.some((alt) => words.some((word) => word.startsWith(alt)))).length;
  const first = terms[0].alternatives.some((alt) => label.startsWith(alt));
  let rank = 1 + misses * 2 + (first ? 0 : 1);
  if (terms.some((term) => ROOM_NUMBER.test(term.word) && item.numbers.includes(term.word))) rank -= 10;
  if (terms.some((term) => term.typo)) rank += 20;
  return rank;
}

const byBuildingName = (buildings, terms) => {
  // Buildings named by a query word (name or alias, typos included).
  const named = new Set();
  for (const term of terms) {
    if (ROOM_NUMBER.test(term.word)) continue;
    for (const building of buildings) {
      const names = normalize(`${building} ${aliasesOf(building)}`).split(/[^a-z0-9]+/);
      if (term.alternatives.some((alt) => names.some((name) => name.startsWith(alt)))) named.add(building);
    }
  }
  return named;
};

/**
 * Stand-ins for a room number with no mapped room: up to three rooms on the
 * same floor with the closest numbers, then that floor in each building
 * (only the buildings named in the query, if any). The floor is the number
 * without its last two digits (1017 -> 10F).
 */
function roomFallback(items, number, terms) {
  const digits = number.replace(/[a-z]$/, "");
  const floor = Number(digits.slice(0, -2));
  const buildings = [...new Set(items.map((item) => item.building))].filter((b) => b !== "Outdoors");
  const named = byBuildingName(buildings, terms);
  const inScope = (item) => item.floorNumber === floor && (named.size === 0 || named.has(item.building));
  const value = Number(digits);
  const rooms = items
    .filter((item) => item.kind === "room" && inScope(item))
    .map((item) => {
      const nums = item.numbers.map((n) => Number(n.replace(/[a-z]$/, ""))).filter(Number.isFinite);
      return { item, gap: nums.length ? Math.min(...nums.map((n) => Math.abs(n - value))) : Infinity };
    })
    .filter(({ gap }) => Number.isFinite(gap))
    .sort((a, b) => a.gap - b.gap)
    .slice(0, 3)
    .map(({ item }) => ({ ...item, key: `fallback:${item.key}`, meta: `Nearest to ${number}, ${item.meta}` }));
  const collator = new Intl.Collator("en", { numeric: true, sensitivity: "base" });
  const floors = buildings
    .filter((building) => named.size === 0 || named.has(building))
    .sort((a, b) => collator.compare(a, b))
    .map((building) => items.find((item) => item.kind === "floor" && item.target === `${building}:${floor}F`))
    .filter(Boolean)
    .map((item) => ({ ...item, key: `fallback:${item.key}`, meta: `${number} is not mapped, try this floor` }));
  return [...rooms, ...floors];
}

/**
 * Items whose text contains every word of the query (letters-only words may
 * be misspelt), best matches first. A room number with no mapped room adds
 * nearby rooms and floors after the real matches.
 */
export function searchPlaces(items, query, limit = MAX_RESULTS) {
  const tokens = queryTokens(query);
  if (tokens.length === 0) return [];
  const terms = expandTokens(items, tokens);
  const collator = new Intl.Collator("en", { numeric: true, sensitivity: "base" });
  const matches = items
    .filter((item) => terms.every((term) => term.alternatives.some((alt) => item.haystack.includes(alt))))
    .map((item) => ({ item, rank: score(item, terms) }))
    .sort(
      (a, b) =>
        a.rank - b.rank ||
        (a.item.kind === "directory") - (b.item.kind === "directory") ||
        collator.compare(a.item.building, b.item.building) ||
        collator.compare(a.item.label, b.item.label),
    )
    .map(({ item }) => item);

  const results = matches.slice(0, limit);
  for (const term of terms) {
    if (!ROOM_NUMBER.test(term.word) || matches.some((item) => item.numbers.includes(term.word))) continue;
    for (const item of roomFallback(items, term.word, terms)) {
      if (results.length >= limit) break;
      if (!results.some((result) => result.target === item.target)) results.push(item);
    }
  }
  return results;
}

/**
 * Every place for browsing with an empty field, grouped by building with
 * Outdoors last: [{name, items}]. Directory entries are left out; they only
 * appear in search results.
 */
export function browseGroups(items) {
  const collator = new Intl.Collator("en", { numeric: true, sensitivity: "base" });
  const groups = new Map();
  for (const item of items) {
    if (item.kind === "directory") continue;
    if (!groups.has(item.building)) groups.set(item.building, []);
    groups.get(item.building).push(item);
  }
  return [...groups.entries()]
    .sort(([a], [b]) => (a === "Outdoors") - (b === "Outdoors") || collator.compare(a, b))
    .map(([name, list]) => ({
      name,
      items: list.sort((a, b) => collator.compare(a.floor, b.floor) || collator.compare(a.label, b.label)),
    }));
}

/**
 * Wires an <input role="combobox"> to its <ul role="listbox">.
 * onSelect(item) is called with the chosen search item; the owner then calls
 * setCommitted(text, title) to show the current selection in the field.
 */
export class PlaceCombobox {
  constructor({ input, listbox, getItems, onSelect }) {
    this.input = input;
    this.listbox = listbox;
    this.getItems = getItems;
    this.onSelect = onSelect;
    this.results = [];
    this.groups = null; // set while browsing with an empty field
    this.active = -1;
    this.committed = "";

    input.addEventListener("input", () => this.update());
    // Typing replaces the current choice instead of editing its label.
    input.addEventListener("focus", () => input.select());
    // A click in an empty field lists every place; focusing alone (Tab, page
    // load) does not, so the list never covers the page uninvited.
    input.addEventListener("click", () => {
      if (input.value.trim() === "" && !this.isOpen) this.update();
    });
    input.addEventListener("keydown", (event) => this.onKeyDown(event));
    input.addEventListener("blur", () => {
      this.close();
      this.input.value = this.committed;
    });
    // Keep focus in the input while an option is clicked.
    listbox.addEventListener("mousedown", (event) => event.preventDefault());
    listbox.addEventListener("click", (event) => {
      const option = event.target.closest("[role=option]");
      if (option) this.choose(Number(option.dataset.index));
    });
  }

  setCommitted(text, title = text) {
    this.committed = text;
    this.input.title = title;
    if (document.activeElement !== this.input) {
      this.input.value = text;
    }
  }

  get isOpen() {
    return !this.listbox.hidden;
  }

  // With text: the best matches, the first one active. With an empty field:
  // every place grouped by building and nothing active, so Enter picks
  // nothing until the person moves to an option.
  update() {
    const query = this.input.value;
    if (query.trim() === "") {
      this.groups = browseGroups(this.getItems());
      this.results = this.groups.flatMap((group) => group.items);
      this.active = -1;
    } else {
      this.groups = null;
      this.results = searchPlaces(this.getItems(), query);
      this.active = this.results.length ? 0 : -1;
    }
    this.render();
    this.open();
  }

  option(item, index) {
    const option = document.createElement("li");
    option.id = `${this.listbox.id}-${index}`;
    option.className = "combobox-option";
    option.setAttribute("role", "option");
    option.dataset.index = String(index);
    option.setAttribute("aria-selected", String(index === this.active));
    const label = document.createElement("span");
    label.className = "option-label";
    label.textContent = item.label;
    const meta = document.createElement("span");
    meta.className = "option-meta";
    meta.textContent = item.meta;
    option.append(label, meta);
    return option;
  }

  render() {
    const { listbox } = this;
    listbox.replaceChildren();
    if (this.groups) {
      let index = 0;
      this.groups.forEach((group, groupIndex) => {
        const wrapper = document.createElement("li");
        wrapper.setAttribute("role", "presentation");
        const heading = document.createElement("div");
        heading.className = "combobox-group";
        heading.id = `${listbox.id}-group-${groupIndex}`;
        heading.setAttribute("role", "presentation");
        heading.textContent = group.name;
        const list = document.createElement("ul");
        list.className = "combobox-group-list";
        list.setAttribute("role", "group");
        list.setAttribute("aria-labelledby", heading.id);
        for (const item of group.items) {
          list.append(this.option(item, index));
          index += 1;
        }
        wrapper.append(heading, list);
        listbox.append(wrapper);
      });
      this.syncActive();
      return;
    }
    if (this.results.length === 0) {
      const empty = document.createElement("li");
      empty.className = "combobox-empty";
      empty.setAttribute("role", "presentation");
      empty.textContent = "No matching room, floor or office";
      listbox.append(empty);
    }
    this.results.forEach((item, index) => listbox.append(this.option(item, index)));
    this.syncActive();
  }

  syncActive() {
    const options = this.listbox.querySelectorAll("[role=option]");
    options.forEach((option, index) => option.setAttribute("aria-selected", String(index === this.active)));
    if (this.active >= 0 && options[this.active]) {
      this.input.setAttribute("aria-activedescendant", options[this.active].id);
      options[this.active].scrollIntoView({ block: "nearest" });
    } else {
      this.input.removeAttribute("aria-activedescendant");
    }
  }

  open() {
    this.listbox.hidden = false;
    this.input.setAttribute("aria-expanded", "true");
  }

  close() {
    this.listbox.hidden = true;
    this.input.setAttribute("aria-expanded", "false");
    this.input.removeAttribute("aria-activedescendant");
  }

  move(delta) {
    if (!this.isOpen) {
      this.update(); // reopen with the current text; the first match is active
      if (this.active < 0 && this.results.length) {
        this.active = 0; // browsing opened from the keyboard starts on the first place
        this.syncActive();
      }
      return;
    }
    const count = this.results.length;
    if (count === 0) return;
    if (this.active < 0) this.active = delta > 0 ? 0 : count - 1;
    else this.active = (this.active + delta + count) % count;
    this.syncActive();
  }

  choose(index) {
    const item = this.results[index];
    if (!item) return;
    this.close();
    this.onSelect(item);
    this.input.value = this.committed;
  }

  onKeyDown(event) {
    switch (event.key) {
      case "ArrowDown":
        event.preventDefault();
        this.move(1);
        break;
      case "ArrowUp":
        event.preventDefault();
        this.move(-1);
        break;
      case "Enter":
        if (this.isOpen && this.active >= 0) {
          event.preventDefault();
          this.choose(this.active);
        }
        break;
      case "Escape":
        if (this.isOpen) {
          event.preventDefault();
          this.close();
        } else {
          this.input.value = this.committed;
        }
        break;
      default:
        break;
    }
  }
}
