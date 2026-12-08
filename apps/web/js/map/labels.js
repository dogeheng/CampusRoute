// Map label placement in screen space. Pure functions: index.js measures the
// text and draws whatever placeLabels() keeps.
//
// Labels are placed greedily, highest priority first. Each label offers a few
// candidate positions; the first one that stays inside the map and clear of
// the route, the markers and the labels already placed wins. A label with no
// clear position is hidden, except required ones (the route's ends), which
// take the position with the fewest conflicts.

const HALO = 3; // the label's light outline, plus a little air

/** Screen rectangle of a text label: x/y is the anchor point on the baseline. */
export function textBox(x, y, width, size, anchor) {
  const x0 = anchor === "middle" ? x - width / 2 : anchor === "end" ? x - width : x;
  return { x0: x0 - HALO, y0: y - size * 0.8 - HALO, x1: x0 + width + HALO, y1: y + size * 0.25 + HALO };
}

const overlaps = (a, b) => a.x0 < b.x1 && b.x0 < a.x1 && a.y0 < b.y1 && b.y0 < a.y1;

const inside = (box, width, height) => box.x0 >= 0 && box.y0 >= 0 && box.x1 <= width && box.y1 <= height;

// Liang-Barsky: does the segment p-q cross the rectangle?
function segmentHits(p, q, box) {
  const dx = q[0] - p[0];
  const dy = q[1] - p[1];
  let t0 = 0;
  let t1 = 1;
  const edges = [
    [-dx, p[0] - box.x0],
    [dx, box.x1 - p[0]],
    [-dy, p[1] - box.y0],
    [dy, box.y1 - p[1]],
  ];
  for (const [denominator, numerator] of edges) {
    if (denominator === 0) {
      if (numerator < 0) return false;
      continue;
    }
    const t = numerator / denominator;
    if (denominator < 0) {
      if (t > t1) return false;
      if (t > t0) t0 = t;
    } else {
      if (t < t0) return false;
      if (t < t1) t1 = t;
    }
  }
  return true;
}

export function pointInPolygon(x, y, polygon) {
  let hit = false;
  for (let i = 0, j = polygon.length - 1; i < polygon.length; j = i, i += 1) {
    const [xi, yi] = polygon[i];
    const [xj, yj] = polygon[j];
    if (yi > y !== yj > y && x < ((xj - xi) * (y - yi)) / (yj - yi) + xi) hit = !hit;
  }
  return hit;
}

function polygonHits(polygon, box) {
  if (pointInPolygon((box.x0 + box.x1) / 2, (box.y0 + box.y1) / 2, polygon)) return true;
  for (let i = 0; i < polygon.length; i += 1) {
    if (segmentHits(polygon[i], polygon[(i + 1) % polygon.length], box)) return true;
  }
  return false;
}

/**
 * @param {Array} requests  {id, priority, width, size, required?, avoidAreas?,
 *   avoidBuildings?, candidates: [{x, y, anchor, overBuildings?}]}; lower
 *   priority numbers are placed first. A candidate with overBuildings skips
 *   the building check.
 * @param {object} scene  {width, height, lines: [[p, q], ...] (route segments),
 *   boxes: [{x0, y0, x1, y1}] (markers), areas: [polygon] (route slabs, avoided
 *   by requests with avoidAreas), buildings: [polygon] (building outlines,
 *   avoided by requests with avoidBuildings)}
 * @returns {Map} id -> {x, y, anchor} for every label that is shown.
 */
export function placeLabels(requests, scene) {
  const placed = [];
  const result = new Map();
  const ordered = requests.map((request, order) => ({ request, order }))
    .sort((a, b) => a.request.priority - b.request.priority || a.order - b.order);

  for (const { request } of ordered) {
    let best = null;
    for (const candidate of request.candidates) {
      const box = textBox(candidate.x, candidate.y, request.width, request.size, candidate.anchor);
      let conflicts = 0;
      if (!inside(box, scene.width, scene.height)) conflicts += 4;
      for (const other of placed) if (overlaps(box, other)) conflicts += 3;
      for (const marker of scene.boxes) if (overlaps(box, marker)) conflicts += 2;
      for (const [p, q] of scene.lines) {
        if (segmentHits(p, q, box)) {
          conflicts += 1;
          break;
        }
      }
      if (request.avoidAreas) {
        for (const area of scene.areas) {
          if (polygonHits(area, box)) {
            conflicts += 1;
            break;
          }
        }
      }
      if (request.avoidBuildings && !candidate.overBuildings) {
        for (const outline of scene.buildings) {
          if (polygonHits(outline, box)) {
            conflicts += 1;
            break;
          }
        }
      }
      if (!best || conflicts < best.conflicts) best = { candidate, box, conflicts };
      if (conflicts === 0) break;
    }
    if (!best || (best.conflicts > 0 && !request.required)) continue;
    placed.push(best.box);
    result.set(request.id, best.candidate);
  }
  return result;
}

/** Convex hull of screen points (monotone chain), counter-clockwise. */
export function convexHull(points) {
  const sorted = [...points].sort((a, b) => a[0] - b[0] || a[1] - b[1]);
  if (sorted.length < 3) return sorted;
  const cross = (o, a, b) => (a[0] - o[0]) * (b[1] - o[1]) - (a[1] - o[1]) * (b[0] - o[0]);
  const half = (list) => {
    const chain = [];
    for (const point of list) {
      while (chain.length >= 2 && cross(chain[chain.length - 2], chain[chain.length - 1], point) <= 0) chain.pop();
      chain.push(point);
    }
    chain.pop();
    return chain;
  };
  return [...half(sorted), ...half([...sorted].reverse())];
}

/** Long names are cut at about `max` characters; the full text goes in a <title>. */
export function shorten(text, max = 28) {
  return text.length > max ? `${text.slice(0, max - 1).trimEnd()}…` : text;
}
