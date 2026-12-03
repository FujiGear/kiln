import { expect, test } from "bun:test";
import type { ClashMod, ForeignClash, ForeignClashes, ProfileMod } from "../src/api/commands";
import { clashLines, placeWords } from "../src/shell/foreignClash";

const entry: ProfileMod = { id: "x", version: "1.0.0", hash: "kdh1:a", enabled: true };
const sf = (id: string, name = id, on: boolean | null = true): ClashMod => ({ kind: "shroudforge", id, name, modules: [`${id}.dll`], on });
const row = (id: string, name: string, on = true, inProfile = true) => ({ kind: "shroudforge" as const, id, name, on, entry: inProfile ? { ...entry, id, enabled: on } : null });

// the report that asked for it: Transmogrification Station's jump on ui/NativeTextLine, which Building Tools' menu looks for
const transmog: ForeignClash = {
  key: "shroudforge:building-tools|shroudforge:transmog-station", a: sf("transmog-station"), b: sf("building-tools"), how: "needs",
  places: [
    { how: "needs", rva: "0xb23c60", symbol: "ui/NativeTextLine", scan: "UI_BEGIN_TEXT", feature: "its menu (required)" },
    { how: "function", rva: "0x2dbe24", symbol: null },
  ],
};
const report = (...clashes: ForeignClash[]): ForeignClashes => ({ session: "2026-12-03T00:29:06Z", clashes, curated: [], off: [] });

test("a sigdb symbol in words: its area, else its name, else the same game code", () => {
  expect(placeWords("ui/NativeTextLine")).toBe("the game's menu and on-screen text code (ui/NativeTextLine)");
  expect(placeWords("items/InventoryRemoveItems")).toBe("the game's item and inventory code (items/InventoryRemoveItems)");
  expect(placeWords("labbot/Thing")).toBe("the game function labbot/Thing");
  expect(placeWords("NoArea")).toBe("the game function NoArea");
  expect(placeWords("toString/x")).toBe("the game function toString/x");
  expect(placeWords(null)).toBe("the same game code");
  expect(placeWords("")).toBe("the same game code");
});

test("both mods named as the Mods list shows them, the feature that stays off, and both switches", () => {
  const rows = [row("transmog-station", "Transmogrification Station"), row("building-tools", "Building Tools")];
  expect(clashLines(report(transmog), rows)).toEqual([{
    key: transmog.key,
    text: "Transmogrification Station changes game code that Building Tools looks for when it starts (the game's menu and on-screen text code (ui/NativeTextLine)). This may stop part of Building Tools from working: its menu (required).",
    off: [{ kind: "shroudforge", id: "transmog-station", name: "Transmogrification Station" }, { kind: "shroudforge", id: "building-tools", name: "Building Tools" }],
  }]);
});

test("the same bytes, one function, no symbol, no feature", () => {
  const dll = (name: string): ClashMod => ({ kind: null, id: null, name, modules: [name], on: null });
  const bytes: ForeignClash = { key: "dll:a.dll|dll:b.dll", a: dll("a.dll"), b: dll("b.dll"), how: "bytes", places: [{ how: "bytes", rva: "0x5005", symbol: "combat/RegenAdd" }] };
  const fn: ForeignClash = { ...transmog, how: "function", places: [transmog.places[1]] };
  const needs: ForeignClash = { ...transmog, places: [{ how: "needs", rva: "0x1", symbol: null }] };
  expect(clashLines(report(bytes, fn, needs), []).map((l) => [l.text, l.off.length])).toEqual([
    ["a.dll and b.dll both change the same bytes of the game's combat code (combat/RegenAdd): their changes may overwrite each other, though mods that chain their hooks can still work together.", 0],
    ["transmog-station and building-tools both change the same game code. Their changes may affect each other, though they can still work together.", 0],
    ["transmog-station changes game code that building-tools looks for when it starts (the same game code). This may stop part of building-tools from working.", 0],
  ]);
});

test("switched off since that start, or off in the backend's view: the pair is gone; a side the profile lacks has no switch", () => {
  expect(clashLines(report(transmog), [row("transmog-station", "T", false), row("building-tools", "B")])).toEqual([]);
  expect(clashLines(report({ ...transmog, b: sf("building-tools", "building-tools", false) }), [])).toEqual([]);
  const lines = clashLines(report(transmog), [row("transmog-station", "T", true, false), row("building-tools", "B")]);
  expect(lines.map((l) => l.off.map((o) => o.id))).toEqual([["building-tools"]]);
  expect(clashLines(null, [])).toEqual([]);
  expect(clashLines(undefined, [])).toEqual([]);
  expect(clashLines(report(), [])).toEqual([]);
});

test("an unattributed profile side never borrows the current profile's switch", () => {
  const other = { ...transmog, a: sf("transmog-station", "Other copy", null) };
  const lines = clashLines(report(other), [row("transmog-station", "Current copy"), row("building-tools", "Building Tools")]);
  expect(lines[0].off.map((m) => m.id)).toEqual(["building-tools"]);
  expect(lines[0].text).toContain("Other copy");
});
