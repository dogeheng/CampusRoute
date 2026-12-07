// Zoom and pan state for the map: screen = world * k + (tx, ty).

const MIN_SCALE = 0.4;
const MAX_SCALE = 40;

export function createView() {
  return { k: 1, tx: 0, ty: 0 };
}

const clampScale = (k) => Math.min(MAX_SCALE, Math.max(MIN_SCALE, k));

/** View that fits world bounds into a width x height box with padding. */
export function fitView(box, width, height, padding = 48, maxScale = 12) {
  if (!box || width <= 0 || height <= 0) return createView();
  const spanX = Math.max(box.maxX - box.minX, 1);
  const spanY = Math.max(box.maxY - box.minY, 1);
  const usableX = Math.max(width - padding * 2, 40);
  const usableY = Math.max(height - padding * 2, 40);
  const k = clampScale(Math.min(usableX / spanX, usableY / spanY, maxScale));
  return {
    k,
    tx: width / 2 - k * (box.minX + spanX / 2),
    ty: height / 2 - k * (box.minY + spanY / 2),
  };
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
