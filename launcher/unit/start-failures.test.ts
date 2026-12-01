import { expect, test } from "bun:test";
import { causeLine, noticeFailures, noticeRows, SHOWN, startKey } from "../src/shell/startFailures";
import type { BootJson, BootState, StartFailure } from "../src/api/commands";

const boot = { pid: 40116, written: "2026-12-01T20:52:20Z" } as BootJson;
const failed: StartFailure[] = [
  { id: "hollow-halls-progression", name: "Hollow Halls Progression", source: "greeneye", sourceName: "Greeneye Loader",
    reason: "did not start: 2 of its 12 signatures were not found in the game's code", cause: "update" },
  { id: "unlock-map-markers", name: "The Worst Map Mod", source: "greeneye", sourceName: "Greeneye Loader", reason: "did not start", cause: "declined" },
  { id: "xhl-vein-mining", source: "kiln", sourceName: "Kiln", reason: "mod xhl-vein-mining: OnLoad failed (...)", cause: "error" },
];
const state = (over: Partial<BootState> = {}): BootState => ({ boot, mods: null, native: null, stale: true, failed, ...over });

test("one notice per start: keyed by boot.json's pid and write time", () => {
  const key = startKey("g", state());
  expect(key).toBe("g:40116:2026-12-01T20:52:20Z");
  expect(startKey("g", state({ boot: { ...boot, written: "2026-12-01T21:00:00Z" } }))).not.toBe(key);
  expect(startKey("g", state({ boot: null }))).toBeNull();
});

test("shown after the game ended and while that start runs; not while a new start waits, not once dismissed", () => {
  const key = startKey("g", state());
  const after = { starting: false, running: false, dismissed: null, key };
  expect(noticeFailures(state(), after)).toHaveLength(3);
  expect(noticeFailures(state({ stale: false }), { ...after, running: true })).toHaveLength(3);
  // the run before's boot.json while a new run goes: not this run's
  expect(noticeFailures(state({ stale: true }), { ...after, running: true })).toEqual([]);
  expect(noticeFailures(state(), { ...after, starting: true })).toEqual([]);
  expect(noticeFailures(state(), { ...after, dismissed: key })).toEqual([]);
  // a dismissed earlier start does not hide this one
  expect(noticeFailures(state(), { ...after, dismissed: "g:1:2026-11-30T10:00:00Z" })).toHaveLength(3);
  expect(noticeFailures(state({ failed: [] }), after)).toEqual([]);
  expect(noticeFailures(undefined, after)).toEqual([]);
});

test("each mod by its display name with one plain line; the id only in the hover", () => {
  const rows = noticeRows(failed, (f) => (f.id === "xhl-vein-mining" ? "XHL Vein Mining" : null));
  expect(rows.map((r) => r.name)).toEqual(["Hollow Halls Progression", "The Worst Map Mod", "XHL Vein Mining"]);
  expect(rows.map((r) => r.line)).toEqual([
    "Needs an update from its author for this game build.",
    "Chose not to start (see Logs).",
    "Failed while starting (see Logs).",
  ]);
  expect(rows[0].title.startsWith("hollow-halls-progression · Greeneye Loader")).toBe(true);
  // no name anywhere: the id is all there is
  expect(noticeRows([failed[2]], () => undefined)[0].name).toBe("xhl-vein-mining");
  expect(causeLine({ ...failed[0], cause: "error" })).toBe("Failed while starting (see Logs).");
});

test("many failures: the first few by name", () => {
  const many = Array.from({ length: SHOWN + 3 }, (_, i) => ({ ...failed[2], id: `m${i}` }));
  expect(noticeRows(many, () => null)).toHaveLength(SHOWN);
});
