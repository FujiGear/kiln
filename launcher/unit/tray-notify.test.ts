// shell/trayNotify.ts (0.2.0-dev.32.9): what needs the player while the launcher is out of sight, said as desktop
// notifications. The page decides what an event is (its key, its page, its words) and sends each one once; the backend
// shows it only out of sight and decides each key once per run (src-tauri/src/notify.rs, its own tests).
import { describe, expect, test } from "bun:test";
import type { StartFailure, UpdateStatus } from "../src/api/commands";
import type { CheckReport, ModUpdateStatus } from "../src/api/updates";
import { NotifyMemory, buildEvent, kilnUpdateEvent, modUpdateItems, modUpdatesEvent, nameList, routeOf, startEvent, toNote } from "../src/shell/trayNotify";
import { trayCanPlay } from "../src/shell/TrayHost";
import { showsByItself } from "../src/shell/AlreadyRunning";

const status = (over: Partial<UpdateStatus>): UpdateStatus => ({
  current: "0.2.0-dev.32.8", channel: "dev", auto: true, install: { kind: "appimage", inPlace: true, reason: null }, page: "https://frostdev.io/kiln",
  phase: "idle", checked: null, available: null, failures: [], progress: null, ready: null, skipped: null, justUpdated: null, taskId: null, error: null,
  ...over,
} as UpdateStatus);
const offer = { version: "0.2.0-dev.32.9", notes: null, date: null, source: "frostdev.io", page: "https://frostdev.io/kiln", runtime: null };

function mod(id: string, name: string, state: ModUpdateStatus["state"], candidate: string | null, source = true): ModUpdateStatus {
  return {
    libraryRef: { kind: "kiln", id, version: "1.0.0" }, name, installedVersion: "1.0.0", candidateVersion: candidate, candidateIdentity: null, state,
    compatibility: "compatible", coverage: "complete", checkedAt: "2026-12-01T10:00:00Z", stale: false, reason: null, pageUrl: "https://github.com/x/y",
    source: source ? { provider: "github", destination: "x/y", origin: "manifest", authenticated: false } : null,
  } as unknown as ModUpdateStatus;
}
const report = (mods: ModUpdateStatus[]): CheckReport => ({ format: 1, checkedAt: "2026-12-01T10:00:00Z", offline: false, mods });
const failure = (id: string, name: string | null): StartFailure => ({ id, name, source: "kiln", sourceName: "Kiln", cause: "error", reason: null } as unknown as StartFailure);

describe("a Kiln update", () => {
  test("found: one event per version, opening the update's notice", () => {
    const e = kilnUpdateEvent(status({ phase: "available", available: offer }));
    expect(e?.key).toBe("kiln-update:available:0.2.0-dev.32.9");
    expect(e?.target).toBe("update");
    expect(e?.title).toBe("Kiln update available");
    expect(e?.body).toBe("Kiln 0.2.0-dev.32.9 is ready to install.");
  });
  test("downloaded and waiting for its restart: its own event", () => {
    const e = kilnUpdateEvent(status({ phase: "ready", ready: { version: "0.2.0-dev.32.9", source: "frostdev.io", installed: true } }));
    expect(e?.key).toBe("kiln-update:ready:0.2.0-dev.32.9");
    expect(e?.body).toContain("Restart the launcher");
  });
  test("nothing for a skipped version, a channel switch (its dialog says it), a check, no status", () => {
    expect(kilnUpdateEvent(status({ phase: "skipped", available: offer, skipped: offer.version }))).toBeNull();
    expect(kilnUpdateEvent(status({ phase: "ready", ready: { version: "0.2.0-dev.32.9", source: "x", installed: true }, switching: "beta" }))).toBeNull();
    expect(kilnUpdateEvent(status({ phase: "checking" }))).toBeNull();
    expect(kilnUpdateEvent(status({ phase: "upToDate" }))).toBeNull();
    expect(kilnUpdateEvent(null)).toBeNull();
  });
});

describe("mod updates", () => {
  const r = report([
    mod("vein", "Vein Miner", "available", "1.2.0"),
    mod("loot", "Auto Loot", "new-upload", "1.0.1"),
    mod("plain", "Plain", "current", null),
    mod("nosrc", "No Source", "available", "2.0.0", false),
  ]);
  test("only mods with a source and an update, each as kind/id@new version", () => {
    expect(modUpdateItems(r).map((i) => i.item)).toEqual(["kiln/loot@1.0.1", "kiln/vein@1.2.0"]);
    expect(modUpdateItems(undefined)).toEqual([]);
  });
  test("one notification for the new ones together, by name", () => {
    const e = modUpdatesEvent(modUpdateItems(r), new Set());
    expect(e?.target).toBe("mods");
    expect(e?.title).toBe("New versions for 2 mods");
    expect(e?.body).toContain("Auto Loot");
    expect(e?.body).toContain("Vein Miner");
  });
  test("a later check names only what is new: never the ones told before", () => {
    const told = new Set(modUpdateItems(r).map((i) => i.item));
    expect(modUpdatesEvent(modUpdateItems(r), told)).toBeNull();
    const more = report([...r.mods, mod("hands", "Busy Hands", "available", "1.3.0")]);
    const e = modUpdatesEvent(modUpdateItems(more), told);
    expect(e?.title).toBe("New version for 1 mod");
    expect(e?.body).toBe("Busy Hands");
    expect(e?.key).toBe("mod-updates:kiln/hands@1.3.0");
    // a newer version of a mod told before is new again
    const newer = report([mod("vein", "Vein Miner", "available", "1.3.0")]);
    expect(modUpdatesEvent(modUpdateItems(newer), told)?.key).toBe("mod-updates:kiln/vein@1.3.0");
  });
});

describe("mods that did not start", () => {
  test("the strip's start, its mods by name (else id), the strip's own title", () => {
    const e = startEvent("client-steam:4242:2026-12-01T10:00:00Z", [failure("xhl-vein", "Vein Mining"), failure("greeneye-ui", null)]);
    expect(e?.key).toBe("mod-start:client-steam:4242:2026-12-01T10:00:00Z");
    expect(e?.target).toBe("start");
    expect(e?.title).toBe("2 mods did not start");
    expect(e?.body).toContain("Vein Mining");
    expect(e?.body).toContain("greeneye-ui");
  });
  test("none without a start or without failures (the strip's rules decided them)", () => {
    expect(startEvent(null, [failure("a", "A")])).toBeNull();
    expect(startEvent("k", [])).toBeNull();
  });
  // (notice-dup, 32.11) the game says it itself: Kiln's toast at the main menu (Kiln.Ui ModStartNotice). A Windows
  // notification for the same start came with it, bottom right with the system's sound: one event, two notices.
  test("while the game runs: no desktop notification, and none for that start after the game is closed", () => {
    const m = new NotifyMemory();
    const failed = [failure("hollow-halls", "Hollow Halls Progression"), failure("find", "Find")];
    const running = startEvent("client-steam:4242:2026-12-02T17:32:00Z", failed, { gameRunning: true });
    // Quiet decisions must reach the backend ledger as well: it survives a frontend reload, this memory does not.
    expect(m.take([running])).toEqual([running!]);
    expect(toNote(running!, { pageVisible: false, gameRunning: true }).quiet).toBe(true);
    // the game closed, the strip still lists that start: told in the game already
    expect(m.take([startEvent("client-steam:4242:2026-12-02T17:32:00Z", failed, { gameRunning: false })])).toEqual([]);
    // a start whose failures are read while no game runs (the launcher opened after the game) is still notified
    const later = startEvent("client-steam:5151:2026-12-02T18:05:00Z", failed, { gameRunning: false });
    expect(m.take([later])).toEqual([later!]);
  });
});

describe("a game version Kiln has not verified", () => {
  const unknown = { sha256: "ab".repeat(32), short: "abababababab", known: false, from: "game" as const };
  const before = "cd".repeat(32);
  test("one per game and exe, after the exe changed", () => {
    const e = buildEvent("client-steam", { build: unknown }, before);
    expect(e?.key).toBe(`game-build:client-steam:${unknown.sha256}`);
    expect(e?.target).toBe("build");
    expect(e?.title).toBe("Enshrouded was updated");
  });
  test("none for a verified build, while Steam still changes the files, without a check or a game", () => {
    expect(buildEvent("client-steam", { build: { ...unknown, known: true } }, before)).toBeNull();
    expect(buildEvent("client-steam", { build: unknown, steamUpdating: true }, before)).toBeNull();
    expect(buildEvent("client-steam", {}, before)).toBeNull();
    expect(buildEvent(null, { build: unknown }, before)).toBeNull();
  });
  test("(review) never for the build first seen: no game update (Kiln's own install, a Steam verify of the same exe)", () => {
    const m = new NotifyMemory();
    // the first status: its build is the one before
    expect(m.firstBuild("client-steam", before)).toBe(before);
    expect(buildEvent("client-steam", { build: { ...unknown, sha256: before } }, m.firstBuild("client-steam", before))).toBeNull();
    // the same build said unverified for a moment: still no update
    expect(buildEvent("client-steam", { build: { ...unknown, sha256: before, known: false } }, m.firstBuild("client-steam", before))).toBeNull();
    // Steam replaced the exe: now it is one
    expect(buildEvent("client-steam", { build: unknown }, m.firstBuild("client-steam", unknown.sha256))?.key).toBe(`game-build:client-steam:${unknown.sha256}`);
    // nothing seen yet for a game: nothing to compare with
    expect(m.firstBuild("other", undefined)).toBeUndefined();
    expect(buildEvent("other", { build: unknown }, undefined)).toBeNull();
  });
});

describe("each event is sent once from the page", () => {
  test("the same key twice is sent once; the mod updates told stay told", () => {
    const m = new NotifyMemory();
    const e = kilnUpdateEvent(status({ phase: "available", available: offer }));
    const items = [{ item: "kiln/vein@1.2.0" }];
    expect(m.take([e, null], items)).toHaveLength(1);
    expect(m.take([e], items)).toHaveLength(0);
    expect(m.modItems.has("kiln/vein@1.2.0")).toBe(true);
    const ready = kilnUpdateEvent(status({ phase: "ready", ready: { version: offer.version, source: "x", installed: true } }));
    expect(m.take([e, ready])).toEqual([ready!]);
  });
  test("the request carries the button's word and what the page knows of being in sight", () => {
    const e = startEvent("k", [failure("a", "A")])!;
    expect(toNote(e, { pageVisible: false, gameRunning: true })).toEqual({ ...e, action: "Open Kiln Launcher", pageVisible: false, gameRunning: true });
    expect(routeOf("update")).toBe("/");
    expect(routeOf(undefined)).toBe("/");
  });
  test("names: a few, then a count", () => {
    expect(nameList(["A"])).toBe("A");
    const s = nameList(["A", "B", "C", "D", "E"]);
    expect(s).toContain("A");
    expect(s).toContain("C");
    expect(s).not.toContain("D");
    expect(s).toContain("2 more");
  });
});

describe("the tray's Play and another start", () => {
  test("Play from the tray only where the Play button would start the game", () => {
    expect(trayCanPlay({ canPlay: true, installed: true })).toBe(true);
    expect(trayCanPlay({ canPlay: true, installed: false })).toBe(false);
    expect(trayCanPlay({ canPlay: false, installed: true })).toBe(false);
  });
  test("a launcher in the tray comes forward by itself, once, only while nothing else is asked of it", () => {
    const own = "0.2.0-dev.32.9";
    const tray = [{ pid: 1, version: own, answers: true, canEnd: true, tray: true }];
    expect(showsByItself(tray, "ask", false, own)).toBe(true);
    expect(showsByItself(tray, "ask", true, own)).toBe(false);
    expect(showsByItself(tray, "notShown", false, own)).toBe(false);
    expect(showsByItself([{ ...tray[0], tray: false }], "ask", false, own)).toBe(false);
    expect(showsByItself([{ ...tray[0], answers: false }], "ask", false, own)).toBe(false);
    expect(showsByItself(undefined, "ask", false, own)).toBe(false);
  });
  test("(review) only a launcher of this version: another version's start asks (Close it and continue stays offered)", () => {
    const tray = [{ pid: 1, version: "0.2.0-dev.32.9", answers: true, canEnd: true, tray: true }];
    expect(showsByItself(tray, "ask", false, "0.2.0-dev.33.0")).toBe(false);
    // this launcher's version not known yet
    expect(showsByItself(tray, "ask", false, null)).toBe(false);
    expect(showsByItself([{ ...tray[0], version: null }], "ask", false, "0.2.0-dev.32.9")).toBe(false);
  });
});
