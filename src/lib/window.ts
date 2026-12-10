import { getCurrentWindow } from "@tauri-apps/api/window";

/**
 * Runs a window action, ignoring the failure that happens when the UI is
 * rendered outside Tauri (e.g. in a plain browser during UI checks).
 */
export function withWindow(action: (win: ReturnType<typeof getCurrentWindow>) => void): void {
  try {
    action(getCurrentWindow());
  } catch {
    // No host window (browser preview): the button is a no-op.
  }
}
