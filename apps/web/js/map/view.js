// Zoom and pan state for the map: screen = world * k + (tx, ty).

const MIN_SCALE = 0.4;
const MAX_SCALE = 40;

export function createView() {
  return { k: 1, tx: 0, ty: 0 };
}

const clampScale = (k) => Math.min(MAX_SCALE, Math.max(MIN_SCALE, k));

/**
 * View that fits world points that carry fixed screen-size extents (labels,
 * markers) into a width x height box. Each item is {x, y, l, r, t, b}: a world
 * point and how many pixels it reaches left, right, up and down. `padding` is
 * {top, right, bottom, left} in pixels. Picks the largest scale up to
 * maxScale at which every item fits, then centres the items in the box.
 */
export function fitScreen(items, width, height, padding, maxScale = 12) {
  if (!items.length || width <= 0 || height <= 0) return createView();
  const range = (k, axis) => {
    const [lo, hi, size, before, after] = axis === "x"
      ? ["l", "r", width, padding.left, padding.right]
      : ["t", "b", height, padding.top, padding.bottom];
    let min = Infinity;
    let max = -Infinity;
    for (const item of items) {
      const at = (axis === "x" ? item.x : item.y) * k;
      min = Math.min(min, at - item[lo]);
      max = Math.max(max, at + item[hi]);
    }
    // Offsets t that keep [min, max] + t inside [before, size - after].
    return { from: before - min, to: size - after - max };
  };
  const fits = (k) => {
    const x = range(k, "x");
    const y = range(k, "y");
    return x.from <= x.to && y.from <= y.to;
  };
  const top = Math.min(maxScale, MAX_SCALE);
  let k = top;
  if (!fits(k)) {
    let low = MIN_SCALE;
    let high = top;
    for (let i = 0; i < 40; i += 1) {
      const mid = (low + high) / 2;
      if (fits(mid)) low = mid;
      else high = mid;
    }
    k = low;
  }
  const x = range(k, "x");
  const y = range(k, "y");
  return { k, tx: (x.from + x.to) / 2, ty: (y.from + y.to) / 2 };
}

/** Scales by `factor` keeping the screen point (sx, sy) fixed. */
export function zoomAt(view, factor, sx, sy) {
  const k = clampScale(view.k * factor);
  const applied = k / view.k;
  return { k, tx: sx - (sx - view.tx) * applied, ty: sy - (sy - view.ty) * applied };
}

export function panBy(view, dx, dy) {
  return { ...view, tx: view.tx + dx, ty: view.ty + dy };
}

export function toScreen(view, point) {
  return [point[0] * view.k + view.tx, point[1] * view.k + view.ty];
}
