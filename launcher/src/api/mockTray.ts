// Mock answers for the tray_* commands (browser mock mode; src/api/mock.ts registers them), as src-tauri/src/tray.rs and
// src-tauri/src/notify.rs answer: once per event key, "off" with Desktop notifications off, "inSight" while the window is
// in sight (always, in a plain browser, unless a test says the launcher is away).
//   `?tray=noHost` (or gamescope, noLibrary, platform): no tray here; `?notify=none`: no notifications here (gamescope
//   has neither); `?trayAway`: the launcher is out of sight from the start (in the tray). Tests and the console:
//   `__kilnMock.tray.away(on)`, `.notes()`, `.menu()`, `.click(kind, target)`.
import type { LauncherSettings, NoTray, NotifyTarget, NotifyVerdict, TrayNote, TrayStatus, TrayTexts } from "./commands";

type Handler = (args: Record<string, unknown>) => unknown;
type Emit = (name: string, payload: unknown) => void;

const params = typeof location !== "undefined" ? new URLSearchParams(location.search) : new URLSearchParams();
const NO_TRAY = ((): NoTray | undefined => {
  const q = params.get("tray");
  return q === "gamescope" || q === "noHost" || q === "noLibrary" || q === "platform" ? q : undefined;
})();
const NO_NOTIFY = params.get("notify") === "none" || NO_TRAY === "gamescope";

let away = params.has("trayAway");
const notes: TrayNote[] = [];
const decided = new Set<string>();
let menu: { texts: TrayTexts | null; canPlay: boolean } = { texts: null, canPlay: true };

export function trayMockHandlers(settings: () => LauncherSettings): Record<string, Handler> {
  return {
    tray_status: (): TrayStatus => ({
      tray: !NO_TRAY, ...(NO_TRAY ? { noTray: NO_TRAY } : {}), notifications: !NO_NOTIFY,
      active: !NO_TRAY && settings().trayOnClose === true, hidden: false,
    }),
    tray_menu: (a) => { menu = { texts: a.texts as TrayTexts, canPlay: !!a.canPlay }; return null; },
    tray_hidden: () => false,
    tray_notify: (a): NotifyVerdict => {
      const n = a.note as TrayNote;
      if (decided.has(n.key)) return "again";
      decided.add(n.key);
      if (NO_NOTIFY) return "unsupported";
      if (settings().desktopNotifications === false) return "off";
      if (!away && n.pageVisible) return "inSight";
      notes.push({ ...n });
      return "shown";
    },
  };
}

export function trayMockHooks(emit: Emit) {
  return {
    /** The launcher is out of sight (hidden in the tray, minimised, behind the game). */
    away: (on = true) => { away = on; },
    /** The notifications shown so far. */
    notes: () => notes.map((n) => ({ ...n })),
    /** The tray menu's words and Play's state, as the page last sent them. */
    menu: () => ({ ...menu }),
    /** A tray item or a notification's click. */
    click: (kind: "open" | "play" | "check", target?: NotifyTarget) => emit("kiln://tray", target ? { kind, target } : { kind }),
  };
}
