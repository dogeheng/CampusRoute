// Map area. For now a quiet placeholder; the 2.5D floor model replaces the
// body of render() and keeps the same subscription to the central state
// (route.data, route.steps, highlightedStep, closed).

import { subscribe } from "./state.js";

const PLATES = `
<svg class="map-plates" viewBox="0 0 180 120" aria-hidden="true" focusable="false">
  <path d="M20 92 L90 112 L160 92 L90 72 Z" fill="#B9D9EB" stroke="#6CA6D9"/>
  <path d="M20 62 L90 82 L160 62 L90 42 Z" fill="#B9D9EB" stroke="#6CA6D9"/>
  <path d="M20 32 L90 52 L160 32 L90 12 Z" fill="#B9D9EB" stroke="#6CA6D9"/>
  <path d="M52 94 L52 34 L118 22" fill="none" stroke="#10253F" stroke-width="6" stroke-linecap="round" stroke-linejoin="round"/>
  <path d="M52 94 L52 34 L118 22" fill="none" stroke="#FFC72C" stroke-width="3.5" stroke-linecap="round" stroke-linejoin="round"/>
</svg>`;

export function mountMap(container) {
  container.innerHTML = `
    <div class="map-empty">
      ${PLATES}
      <p class="map-empty-title">Floor map</p>
      <p class="map-empty-text">The building model will show the route here, floor by floor.</p>
      <p class="map-focus" hidden></p>
    </div>`;
  const focus = container.querySelector(".map-focus");

  const render = (state) => {
    const step = state.highlightedStep !== null ? state.route.steps[state.highlightedStep] : null;
    focus.hidden = !step;
    focus.textContent = step ? step.text : "";
  };

  subscribe((state, previous, changed) => {
    if (changed.includes("highlightedStep") || changed.includes("route")) {
      render(state);
    }
  });
}
