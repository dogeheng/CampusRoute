// Thin client for campusroute_server. Errors are normalized into ApiError so
// the interface can explain them without showing raw exceptions.

export class ApiError extends Error {
  /**
   * @param {'network'|'server'|'unknown_node'|'invalid_request'|'bad_response'} kind
   * @param {string} message  server message, for logs only
   */
  constructor(kind, message) {
    super(message);
    this.name = "ApiError";
    this.kind = kind;
  }
}

async function getJson(path, signal) {
  let response;
  try {
    response = await fetch(path, { signal, headers: { Accept: "application/json" } });
  } catch (error) {
    if (error.name === "AbortError") throw error;
    throw new ApiError("network", String(error));
  }

  let body = null;
  try {
    body = await response.json();
  } catch (error) {
    if (error.name === "AbortError") throw error;
    throw new ApiError(response.ok ? "bad_response" : "server", `HTTP ${response.status}`);
  }

  if (!response.ok) {
    const code = body && body.code;
    if (code === "unknown_node" || code === "invalid_request") {
      throw new ApiError(code, body.message || "");
    }
    throw new ApiError("server", (body && body.message) || `HTTP ${response.status}`);
  }
  return body;
}

export function fetchMap(signal) {
  return getJson("/api/map", signal);
}

/**
 * @param {{from: string, to: string, mode: string, closed: string[], closedElevators: string[], cuidStreetAccess?: boolean}} request
 * @returns {Promise<object>} the /api/route body ("ok" or "no_route")
 */
export function fetchRoute({ from, to, mode, closed, closedElevators, cuidStreetAccess }, signal) {
  const params = new URLSearchParams({ from, to, mode });
  if (cuidStreetAccess) params.set("cuid", "1");
  if (closed.length) params.set("closed", closed.join(","));
  if (closedElevators.length) params.set("closed_elevators", closedElevators.join(","));
  return getJson(`/api/route?${params}`, signal);
}
