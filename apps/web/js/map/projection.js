// Axonometric projection from the campus plane to the screen. Pure functions.
//
// Input: plane coordinates in orthophoto pixels (x east-ish, y south-ish)
// and an elevation in meters. The plane is first turned into street-aligned
// meters (s along West 120th Street, t from the street toward the campus),
// then rotated by the view yaw and tilted by the view pitch. The viewer
// stands on the campus side looking north toward the street, so the four
// buildings, which line the street, sit side by side instead of hiding one
// another. Screen units are meters; y grows downward as in SVG.

const radians = (degrees) => (degrees * Math.PI) / 180;

/**
 * @param {object} options
 * @param {number} options.streetAxisDeg  street bearing in the plane, degrees from +x
 * @param {number} options.metersPerPx
 * @param {number} options.yawDeg         turn of the view around the vertical axis
 * @param {number} options.pitchDeg       view elevation above the ground plane
 * @param {number} options.exaggeration   vertical exaggeration of elevations
 * @param {number} options.baseElevation  elevation drawn at screen height 0
 */
export function createProjection({ streetAxisDeg, metersPerPx, yawDeg, pitchDeg, exaggeration, baseElevation }) {
  const axis = radians(streetAxisDeg);
  const along = [Math.cos(axis), Math.sin(axis)];
  const across = [-Math.sin(axis), Math.cos(axis)];
  const yaw = radians(yawDeg);
  const pitch = radians(pitchDeg);
  const cosYaw = Math.cos(yaw);
  const sinYaw = Math.sin(yaw);
  const sinPitch = Math.sin(pitch);
  const heightScale = Math.cos(pitch) * exaggeration;

  // Street-aligned meters, rotated by the yaw: [x across the screen, depth].
  const ground = (xy) => {
    const s = (xy[0] * along[0] + xy[1] * along[1]) * metersPerPx;
    const t = (xy[0] * across[0] + xy[1] * across[1]) * metersPerPx;
    return [s * cosYaw + t * sinYaw, -s * sinYaw + t * cosYaw];
  };

  return {
    /** Screen point for a plane point at elevation z (meters). */
    project(xy, z) {
      const [x, depth] = ground(xy);
      return [x, depth * sinPitch - (z - baseElevation) * heightScale];
    },
    /** Larger is nearer the viewer; used for painter's ordering. */
    depth(xy) {
      return ground(xy)[1];
    },
  };
}

/** Bounding box of screen points: {minX, minY, maxX, maxY}, or null. */
export function bounds(points) {
  if (!points.length) return null;
  let minX = Infinity;
  let minY = Infinity;
  let maxX = -Infinity;
  let maxY = -Infinity;
  for (const [x, y] of points) {
    if (x < minX) minX = x;
    if (y < minY) minY = y;
    if (x > maxX) maxX = x;
    if (y > maxY) maxY = y;
  }
  return { minX, minY, maxX, maxY };
}

/** Plane-space centroid of a polygon's vertices. */
export function centroid(points) {
  let x = 0;
  let y = 0;
  for (const point of points) {
    x += point[0];
    y += point[1];
  }
  return [x / points.length, y / points.length];
}
