export type Palette = "mango" | "warm-gray";
export type Mode = "light" | "dark" | "system";

const PALETTE_KEY = "lumen.palette";
const MODE_KEY = "lumen.mode";

export interface ThemeState {
  palette: Palette;
  mode: Mode;
}

export function readTheme(): ThemeState {
  const palette = localStorage.getItem(PALETTE_KEY);
  const mode = localStorage.getItem(MODE_KEY);
  return {
    palette: palette === "warm-gray" ? "warm-gray" : "mango",
    mode: mode === "dark" || mode === "light" ? mode : "system",
  };
}

let media: MediaQueryList | null = null;

function resolved(mode: Mode): "light" | "dark" {
  if (mode !== "system") return mode;
  return window.matchMedia("(prefers-color-scheme: dark)").matches ? "dark" : "light";
}

/**
 * Applies the two-axis theme model shared with the MangoDisk design: the palette lives on
 * `data-color-theme`, the light/dark mode on `data-theme`.
 */
export function applyTheme(state: ThemeState): void {
  const root = document.documentElement;
  root.dataset.colorTheme = state.palette;
  root.dataset.theme = resolved(state.mode);

  media?.removeEventListener("change", syncSystem);
  media = state.mode === "system" ? window.matchMedia("(prefers-color-scheme: dark)") : null;
  media?.addEventListener("change", syncSystem);
}

function syncSystem() {
  const state = readTheme();
  if (state.mode === "system") {
    document.documentElement.dataset.theme = resolved("system");
  }
}

export function saveTheme(state: ThemeState): void {
  localStorage.setItem(PALETTE_KEY, state.palette);
  localStorage.setItem(MODE_KEY, state.mode);
  applyTheme(state);
}
