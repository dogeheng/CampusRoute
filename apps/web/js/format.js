// Display formatting shared by the panel and, later, the map.

/** 149 -> "2 min 29 s", 45 -> "45 s", 180 -> "3 min". */
export function formatDuration(seconds) {
  const total = Math.max(0, Math.round(seconds));
  if (total < 60) return `${total} s`;
  const minutes = Math.floor(total / 60);
  const rest = total % 60;
  if (minutes >= 60) {
    const hours = Math.floor(minutes / 60);
    const mins = minutes % 60;
    return mins ? `${hours} h ${mins} min` : `${hours} h`;
  }
  return rest ? `${minutes} min ${rest} s` : `${minutes} min`;
}

/** 194.2 -> "194 m", 1234 -> "1.2 km"; null when unknown. */
export function formatDistance(meters) {
  if (meters === null || meters === undefined || !Number.isFinite(meters)) return null;
  if (meters >= 1000) return `${(meters / 1000).toFixed(1)} km`;
  return `${Math.round(meters)} m`;
}

export function plural(count, one, many = `${one}s`) {
  return `${count} ${count === 1 ? one : many}`;
}

/** "Pupin 6F", or just the building when the floor is unknown. */
export function floorName(building, floorLabel) {
  if (building === "Outdoors") return "Outdoors";
  if (!floorLabel || floorLabel === "unknown") return building;
  return `${building} ${floorLabel}`;
}

/** "6F" for display inside a building, "unknown" becomes "an unknown floor". */
export function levelName(floorLabel) {
  return !floorLabel || floorLabel === "unknown" ? "an unknown floor" : floorLabel;
}

/** Suffix for floors with a door to the campus platform or to the street. */
export const GROUND_NAMES = { campus: "campus level", street: "street level" };
