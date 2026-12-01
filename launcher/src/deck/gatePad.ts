// The controller on the start's own screens (0.2.0-dev.32.7): the dialogs that come up before either UI mounts
// (shell/DataFolderGate.tsx: a broken pointer, a move in another window, an unfinished copy's removal;
// shell/SnapshotGate.tsx: the beta copy's dialog; shell/AlreadyRunning.tsx: "Kiln Launcher is already running"). The Deck
// UI's dialogs (deck/ui.tsx) are not up yet there, so these desktop dialogs take the same input as the Deck's: the D-pad
// and the left stick move focus to the nearest button (deck/focus.ts), A presses the focused one (nothing focused: the
// dialog's [data-autofocus] or first button takes focus first), B calls `back` when the screen has one. Every source of
// deck/input.ts counts: the native reader (started here only when the start would show the Deck UI: `--deck`, or a
// Steam Deck / gamescope session; deck/mode.tsx), the browser Gamepad API, and the keys Steam Input's templates send.
import { useEffect, useRef } from "react";
import * as api from "../api/commands";
import type { AppInfo } from "../api/commands";
import { candidates, focusEl, focusable, move } from "./focus";
import { isDir, nativeReaderOff, nativeReaderOn, useDeckInput, usePads, type Press } from "./input";

/** The start would show the Deck UI (deck/mode.tsx chooseUi, before settings can be read). */
export function deckStart(info: AppInfo | null | undefined): boolean {
  const forced = info?.deck?.forced;
  if (forced === "deck") return true;
  if (forced === "desktop") return false;
  return !!info?.deck?.detected;
}

/** The dialog on top (the gates render one at a time; a dialog over a dialog is the last in the page). */
function topDialog(): HTMLElement | null {
  const all = document.querySelectorAll<HTMLElement>('[role="dialog"]');
  return all[all.length - 1] ?? null;
}

/** The dialog's first stop: its [data-autofocus], else its first button. */
function focusStart(scope: HTMLElement) {
  const list = candidates(scope);
  const pick = list.find((el) => el.hasAttribute("data-autofocus")) ?? list[0];
  if (pick) focusEl(pick);
}

/** What one press does in the top dialog (exported for tests). */
export function gatePress(p: Press, back?: () => void) {
  if (!p.pressed) return;
  const scope = topDialog();
  if (!scope) return;
  if (isDir(p.button)) {
    const cur = document.activeElement as HTMLElement | null;
    if (!cur || !scope.contains(cur) || !focusable(cur)) focusStart(scope);
    else move(scope, p.button);
    return;
  }
  if (p.repeat) return;
  if (p.button === "a") {
    const el = document.activeElement as HTMLElement | null;
    if (!el || !scope.contains(el) || el === scope || !focusable(el)) { focusStart(scope); return; }
    el.click();
    return;
  }
  if (p.button === "b") back?.();
}

/** Mounts the controller on a start screen while it is shown. `back`: B (absent: B does nothing, as these screens'
 *  dialogs cannot be dismissed). */
export function useGatePad(back?: () => void) {
  const backRef = useRef(back);
  backRef.current = back;
  useDeckInput({ press: (p) => gatePress(p, backRef.current) });
  // the native reader (Linux evdev), only for a start that would show the Deck UI; the Deck UI takes it over later
  // (input.ts nativeReaderOn: the hand-over never leaves it off)
  useEffect(() => {
    if (!api.isTauri()) return;
    let live = true, started = false;
    api.appInfo().then((info) => {
      if (!live || !deckStart(info)) return;
      started = true;
      return nativeReaderOn().then((st) => {
        if (live && st) usePads.setState({ native: Object.fromEntries(st.devices.map((d) => [d.device, { name: d.name, vendor: d.vendor, product: d.product }])) });
      });
    }).catch(() => {});
    return () => {
      live = false;
      if (!started) return;
      usePads.setState({ native: {}, nativeSeen: false });
      nativeReaderOff().catch(() => {});
    };
  }, []);
}

/** The same as a component, for a screen whose dialog is one branch of a component that renders other things too
 *  (shell/SnapshotGate.tsx). */
export function GatePad({ back }: { back?: () => void }) {
  useGatePad(back);
  return null;
}
