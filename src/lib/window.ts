import { invoke } from "@tauri-apps/api/core";
import { getCurrentWindow } from "@tauri-apps/api/window";

/**
 * Runs a window action, ignoring the failure that happens when the UI is
 * rendered outside Tauri (e.g. in a plain browser during UI checks).
 */
export function withWindow(action: (win: ReturnType<typeof getCurrentWindow>) => Promise<unknown> | void): void {
  try {
    void action(getCurrentWindow());
  } catch {
    // No host window (browser preview): the button is a no-op.
  }
}

/**
 * Launcher behaviour: step out of the way once the user picked something.
 * Uses our own command because the window plugin call can fail silently.
 */
export function hideWindow(): void {
  void invoke("hide_window").catch(() => {
    // Not running under Tauri (browser preview).
  });
}
