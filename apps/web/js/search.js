// Place search: the searchable index and an ARIA combobox (list autocomplete
// with automatic selection of the first match).

import { floorName } from "./format.js";

const SEARCHABLE_KINDS = new Set(["room", "floor", "outdoor"]);
const MAX_RESULTS = 8;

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
      haystack: normalize([label, location.id, location.building, meta].join(" ")),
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
      haystack: normalize([entry.label, entry.room_on_sign ?? "", place, entry.target_building ?? ""].join(" ")),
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
    this.active = -1;
    this.committed = "";

    input.addEventListener("input", () => this.update());
    // Typing replaces the current choice instead of editing its label.
    input.addEventListener("focus", () => input.select());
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

  update() {
    const query = this.input.value;
    this.results = searchPlaces(this.getItems(), query);
    this.active = this.results.length ? 0 : -1;
    if (query.trim() === "") {
      this.close();
      return;
    }
    this.render();
    this.open();
  }

  render() {
    const { listbox } = this;
    listbox.replaceChildren();
    if (this.results.length === 0) {
      const empty = document.createElement("li");
      empty.className = "combobox-empty";
      empty.setAttribute("role", "presentation");
      empty.textContent = "No matching room, floor or office";
      listbox.append(empty);
    }
    this.results.forEach((item, index) => {
      const option = document.createElement("li");
      option.id = `${listbox.id}-${index}`;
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
      listbox.append(option);
    });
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
    this.active = (this.active + delta + count) % count;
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
