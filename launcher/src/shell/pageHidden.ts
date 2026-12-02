// (0.2.0-dev.32.9) Whether the page is hidden: its window hidden in the tray (src-tauri/src/tray.rs) or minimised, where
// the system says so. A restart countdown never runs out of sight (shell/UpdateNotice.tsx); a notification says the page
// is hidden (shell/TrayHost.tsx).
import { useSyncExternalStore } from "react";

function subscribe(changed: () => void) {
  document.addEventListener("visibilitychange", changed);
  return () => document.removeEventListener("visibilitychange", changed);
}

export function usePageHidden(): boolean {
  return useSyncExternalStore(subscribe, () => document.visibilityState === "hidden", () => false);
}
