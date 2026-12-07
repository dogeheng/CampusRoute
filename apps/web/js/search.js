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

const aliasesOf = (building) => (BUILDING_ALIASES[building] ?? []).join(" ");

const normalize = (text) =>
  text
    .toLowerCase()
    .normalize("NFKD")
    .replace(/[̀-ͯ]/g, "")
    .replace(/[–—]/g, "-");

/**
 * Searchable items: rooms, floors and outdoor places, plus directory entries
 * that resolve to their floor. Corridor waypoints and other building
 * endpoints are left out.
 */
export function buildSearchIndex(map, locationsById) {
  const items = [];
  for (const location of map.locations) {
    if (!SEARCHABLE_KINDS.has(location.kind)) continue;
    const label = location.label || location.id;
    const place = location.kind === "outdoor" ? "Outdoors" : floorName(location.building, location.floor_label);
    const meta = place === label ? "Floor" : place;
    items.push({
      key: `location:${location.id}`,
      target: location.id,
      label,
      meta,
      kind: location.kind,
      building: location.building,
      floor: location.floor_label ?? "",
      haystack: normalize([label, location.id, location.building, meta, aliasesOf(location.building)].join(" ")),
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
      haystack: normalize(
        [entry.label, entry.room_on_sign ?? "", place, entry.target_building ?? "", aliasesOf(floor.building)].join(" "),
      ),
    });
  }
  return items;
}

// Lower is better: exact label, then labels where every query word starts a
// word ("room 7" -> "Room 705" before "Room 207"), then the label prefix.
function score(item, tokens) {
  const label = normalize(item.label);
  if (label === tokens.join(" ")) return 0;
  const words = label.split(/[\s,()-]+/);
  const misses = tokens.filter((token) => !words.some((word) => word.startsWith(token))).length;
  return 1 + misses * 2 + (label.startsWith(tokens[0]) ? 0 : 1);
}

/** Items whose text contains every word of the query, best matches first. */
export function searchPlaces(items, query, limit = MAX_RESULTS) {
  const tokens = normalize(query).split(/\s+/).filter(Boolean);
  if (tokens.length === 0) return [];
  const collator = new Intl.Collator("en", { numeric: true, sensitivity: "base" });
  return items
    .filter((item) => tokens.every((token) => item.haystack.includes(token)))
    .map((item) => ({ item, rank: score(item, tokens) }))
    .sort(
      (a, b) =>
        a.rank - b.rank ||
        collator.compare(a.item.building, b.item.building) ||
        collator.compare(a.item.label, b.item.label),
    )
    .slice(0, limit)
    .map(({ item }) => item);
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
 * setCommitted(text) to show the current selection in the field.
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
    input.addEventListener("focus", () => {
      input.select();
      if (input.value.trim() === "") this.update(); // browse every place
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

  setCommitted(text) {
    this.committed = text;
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
