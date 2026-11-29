// Typed field editors (src/admin/pick/fields.tsx): what a field of the content registries (content_fields), of the
// kept item edits (item_edit_fields) and of the game data (template_fields, gamedata_get) is edited with, from its
// schema; a value's text and back; lists as rows.   bun test unit/admin-pick-fields.test.tsx
import { expect, test } from "bun:test";
import { renderToStaticMarkup } from "react-dom/server";
import { ListRows, TypedInput, contentSpec, entryLeaves, flattenJson, floatStep, gameDataSpec, intRange, parseContentValue, sameValue, showValue, toContentValue } from "../src/admin/pick/fields";
import type { ContentField } from "../src/admin/types";

const f = (o: Partial<ContentField> & { path: string }): ContentField => ({ type: "uint16", valueType: "int", writable: true, enumKind: "plain", ...o });
const noop = () => {};
const count = (h: string, re: RegExp) => (h.match(re) ?? []).length;

test("a content field's editor comes from its schema: enum, flags, bool, whole number with the type's range, fraction, seconds", () => {
  expect(contentSpec(f({ path: "rarity", type: "ItemRarity", enumKind: "enum", options: ["Common", "Rare"] }))).toEqual({ kind: "enum", options: ["Common", "Rare"] });
  expect(contentSpec(f({ path: "hideMask", type: "HideMask", enumKind: "flags", options: ["Hair", "Beard"] }))).toEqual({ kind: "flags", options: ["Hair", "Beard"] });
  expect(contentSpec(f({ path: "unlocked", type: "bool", valueType: "bool" }))).toEqual({ kind: "bool" });
  expect(contentSpec(f({ path: "maxStackSize", type: "uint16" }))).toEqual({ kind: "int", min: 0, max: 65535, step: 1 });
  expect(contentSpec(f({ path: "rolls", type: "keen::uint8" }))).toEqual({ kind: "int", min: 0, max: 255, step: 1 });
  expect(contentSpec(f({ path: "offset", type: "sint8" }))).toMatchObject({ kind: "int", min: -128, max: 127 });
  expect(contentSpec(f({ path: "weight", type: "float32", valueType: "float" }))).toEqual({ kind: "float" });
  expect(contentSpec(f({ path: "useCooldown", type: "Time", valueType: "time" }))).toEqual({ kind: "time", min: 0, step: 0.25, unit: "s" });
  // a reference or a text the server cannot set is shown, not edited
  expect(contentSpec(f({ path: "objectId", type: "Guid", valueType: "guid", writable: false }))).toEqual({ kind: "readonly" });
  expect(contentSpec(f({ path: "description", type: "LocaTagId", valueType: "string", writable: false }))).toEqual({ kind: "readonly" });
  expect(intRange("uint32")).toEqual({ min: 0, max: 4294967295 });
  expect(intRange("ItemRarity")).toBeNull();
});

test("a content value's text reads as its type and is sent as content_set takes it", () => {
  expect(parseContentValue({ kind: "bool" }, "true")).toBe(true);
  expect(parseContentValue({ kind: "int" }, "500")).toBe(500);
  expect(parseContentValue({ kind: "time" }, "0.75s")).toBe(0.75);
  expect(parseContentValue({ kind: "flags" }, "Hair, Beard")).toEqual(["Hair", "Beard"]);
  expect(parseContentValue({ kind: "flags" }, "")).toEqual([]);
  expect(parseContentValue({ kind: "enum" }, "Rare")).toBe("Rare");
  expect(toContentValue({ kind: "flags" }, ["Hair", "Beard"])).toBe("Hair,Beard");
  expect(toContentValue({ kind: "int" }, 12)).toBe(12);
  expect(toContentValue({ kind: "bool" }, false)).toBe(false);
});

test("a game data field's editor comes from its type and its value: numbers, switches, lists, and raw JSON for the rest", () => {
  expect(gameDataSpec("keen::float32", 2.5)).toEqual({ kind: "float" });
  expect(gameDataSpec("keen::Time", 10)).toEqual({ kind: "time", step: 0.25, unit: "s" });
  expect(gameDataSpec("keen::uint8", 3)).toEqual({ kind: "int", min: 0, max: 255, step: 1 });
  expect(gameDataSpec("keen::bool", true)).toEqual({ kind: "bool" });
  expect(gameDataSpec("", 12)).toEqual({ kind: "int", step: 1 });
  expect(gameDataSpec("", 1.5)).toEqual({ kind: "float" });
  // a fraction without a step of its own steps by its size
  expect([0.75, 2.5, 40, 250, null].map(floatStep)).toEqual([0.05, 0.1, 1, 5, 0.05]);
  expect(gameDataSpec("keen::Flags", ["Move", "Patrol"])).toEqual({ kind: "list", of: "text" });
  expect(gameDataSpec("", [1, 2])).toEqual({ kind: "list", of: "number" });
  expect(gameDataSpec("keen::Faction", "Fogger")).toEqual({ kind: "text" });
  expect(gameDataSpec("keen::Vec3", { x: 1 })).toEqual({ kind: "json" });
  expect(gameDataSpec("", null)).toEqual({ kind: "json" });
  expect(gameDataSpec("", [{ a: 1 }])).toEqual({ kind: "json" });
});

test("an entry's JSON as rows: one per leaf, lists of plain values as one row", () => {
  expect(flattenJson({ Health: { max: 120, regen: 0.5 }, Flags: ["Move"], Loot: { tables: [{ id: "a" }] }, name: "x" })).toEqual([
    { path: "Health.max", value: 120 },
    { path: "Health.regen", value: 0.5 },
    { path: "Flags", value: ["Move"] },
    { path: "Loot.tables[0].id", value: "a" },
    { path: "name", value: "x" },
  ]);
  expect(flattenJson(5)).toEqual([{ path: "", value: 5 }]);
  expect(flattenJson({ a: {} , b: [] })).toEqual([{ path: "a", value: {} }, { path: "b", value: [] }]);
});

test("values compare and show as an admin reads them", () => {
  expect(sameValue(["Move"], ["Move"])).toBe(true);
  expect(sameValue(["Move"], ["Move", "Patrol"])).toBe(false);
  expect(sameValue(1, 1.0)).toBe(true);
  expect(showValue(["Move", "Patrol"])).toBe("Move, Patrol");
  expect(showValue("Fogger")).toBe("Fogger");
  expect(showValue({ mul: 1.5 })).toBe('{"mul":1.5}');
  expect(showValue(true)).toBe("true");
});

test("the controls: a switch, a choice, chips, a slider for a small range, a stepper with its unit, rows for a list", () => {
  expect(renderToStaticMarkup(<TypedInput spec={{ kind: "bool" }} value={true} onChange={noop} aria-label="unlocked" />)).toMatch(/role="switch"[^>]*checked|checked[^>]*role="switch"/);
  expect(renderToStaticMarkup(<TypedInput spec={{ kind: "enum", options: ["Common", "Rare"] }} value="Rare" onChange={noop} aria-label="rarity" />)).toContain('role="radiogroup"');
  const chips = renderToStaticMarkup(<TypedInput spec={{ kind: "flags", options: ["Hair", "Beard"] }} value={["Hair"]} onChange={noop} aria-label="hideMask" />);
  expect(count(chips, /aria-pressed="true"/g)).toBe(1);
  expect(renderToStaticMarkup(<TypedInput spec={{ kind: "int", min: 0, max: 255, step: 1 }} value={3} onChange={noop} aria-label="rolls" />)).toContain('type="range"');
  const big = renderToStaticMarkup(<TypedInput spec={{ kind: "int", min: 0, max: 65535, step: 1 }} value={500} onChange={noop} aria-label="maxStackSize" />);
  expect(big).not.toContain('type="range"');
  expect(big).toContain("ka-stepper");
  expect(renderToStaticMarkup(<TypedInput spec={{ kind: "time", min: 0, step: 0.25, unit: "s" }} value={0.75} onChange={noop} aria-label="useCooldown" />)).toContain('<span class="ka-unit">s</span>');
  expect(renderToStaticMarkup(<TypedInput spec={{ kind: "text" }} value="Fogger" onChange={noop} aria-label="faction" />)).toMatch(/<input[^>]*value="Fogger"/);
  // a list: one row per value with its remove button, and an add row
  const rows = renderToStaticMarkup(<ListRows value={["Move", "Patrol"]} of="text" onChange={noop} aria-label="Flags" />);
  expect(count(rows, /<input/g)).toBe(3);
  expect(count(rows, /aria-label="Remove Move"|aria-label="Remove Patrol"/g)).toBe(2);
  expect(rows).toMatch(/<button[^>]*>Add<\/button>/);
});

test("a whole game data entry (gamedata_get, path \"\"): the node's value as rows with the paths gamedata_set takes", () => {
  // what kiln.gamedata answers for the whole entry (GameDataEntry.GetJson, native t_get_json): a node around it
  const node = { path: "", type: "keen::BuffResource", value: { Health: { max: 120 }, events: [{ $type: "keen::SetAnimationEvent", animationName: "Idle" }], Flags: ["Move"] }, address: 1234567 };
  expect(entryLeaves(node)).toEqual([
    { path: "Health.max", value: 120, writable: true },
    { path: "events[0].$type", value: "keen::SetAnimationEvent", writable: false },
    { path: "events[0].animationName", value: "Idle", writable: true },
    { path: "Flags", value: ["Move"], writable: true },
  ]);
  // never the node's own keys (an "address" stepper would set a path that does not exist)
  expect(entryLeaves(node).map((r) => r.path)).not.toContain("address");
  // an answer that is already the entry (nothing around it) as it is
  expect(entryLeaves({ Speed: { walk: 2.5 } })).toEqual([{ path: "Speed.walk", value: 2.5, writable: true }]);
  expect(entryLeaves(undefined)).toEqual([]);
});
