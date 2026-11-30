// The creature picker (src/admin/pick/CreaturePicker.tsx) over the server's catalog (creature_catalog): what a row
// says (display name, template name in small text, kind, level, boss), the search, the existing id's name, and the
// text box where the server has no catalog.   bun test unit/admin-creature-picker.test.tsx
import { expect, test } from "bun:test";
import { renderToStaticMarkup } from "react-dom/server";
import { CreaturePickerView, creatureOptions, type CreatureRow } from "../src/admin/pick/CreaturePicker";
import { optionFor, rankOptions } from "../src/admin/pick/logic";

const CATALOG: CreatureRow[] = [
  { guid: "478381c5-585f-4264-b373-dbb1ea596eca", name: "Enemy_Wildlife_Wolf_T2", display: "Wolf", kind: "wildlife", faction: "Wildlife", level: 5, levelMax: 30, boss: false },
  { guid: "5d1f2a0c-1111-4222-8333-444455556666", name: "Enemy_Fell_Wispwyvern", display: "Fell Wispwyvern", kind: "enemy", faction: "Fell", level: 25, levelMax: 25, boss: true },
  { guid: "6e2a3b1d-1111-4222-8333-444455556666", name: "Enemy_Scavenger_Melee_T1", display: "", kind: "enemy", faction: "Scavenger", level: 1, levelMax: 10, boss: false },
  { guid: "7f3b4c2e-1111-4222-8333-444455556666", name: "kiln:frost_wolf", display: "Frost Wolf", kind: "wildlife", faction: "Wildlife", level: 12, levelMax: 30, boss: false, runtime: true },
];
const noop = () => {};

test("a row: the display name, the template name as its ref (never drawn), its kind's group, level and boss", () => {
  const o = creatureOptions(CATALOG);
  const wolf = o.find((x) => x.id === "Enemy_Wildlife_Wolf_T2")!;
  expect(wolf).toMatchObject({ name: "Wolf", group: "Wildlife" });
  expect(wolf.tags?.map((g) => g.label)).toEqual(["level 5–30"]);
  const boss = o.find((x) => x.id === "Enemy_Fell_Wispwyvern")!;
  expect(boss.group).toBe("Enemies");
  expect(boss.tags?.map((g) => g.label)).toEqual(["level 25", "boss"]);
  // the catalog's name is what players call it, never a guess
  expect(wolf.guess).toBe(false);
  // a template without a display name: a readable guess made from its template name, marked as one (never the
  // template name itself as the name; that is only its ref)
  expect(o.find((x) => x.id === "Enemy_Scavenger_Melee_T1")).toMatchObject({ name: "Scavenger Melee (T1)", guess: true, ref: "Enemy_Scavenger_Melee_T1" });
  // a mod's variant says so
  expect(o.find((x) => x.id === "kiln:frost_wolf")!.tags?.map((g) => g.label)).toEqual(["level 12–30", "added by a mod"]);
  // enemies first, then wildlife; each by name
  expect(o.map((x) => x.name)).toEqual(["Fell Wispwyvern", "Scavenger Melee (T1)", "Frost Wolf", "Wolf"]);
  // its tile is its kind's glyph for now (the game ships no picture per creature); keyed by the template for later
  expect(wolf.icon).toBe("Enemy_Wildlife_Wolf_T2");
});

test("search: by display name, by template name, by GUID and by faction", () => {
  const o = creatureOptions(CATALOG);
  expect(rankOptions(o, "wolf").map((x) => x.name)).toEqual(["Wolf", "Frost Wolf"]);
  expect(rankOptions(o, "scavenger_melee").map((x) => x.id)).toEqual(["Enemy_Scavenger_Melee_T1"]);
  expect(rankOptions(o, "478381c5").map((x) => x.name)).toEqual(["Wolf"]);
  expect(rankOptions(o, "fell").map((x) => x.name)).toEqual(["Fell Wispwyvern"]);
});

test("stored by template name (creature_spawn, spawners, groups) or by GUID (the Spawn page's op)", () => {
  expect(optionFor(creatureOptions(CATALOG), "Enemy_Fell_Wispwyvern")?.name).toBe("Fell Wispwyvern");
  const byGuid = creatureOptions(CATALOG, "guid");
  expect(optionFor(byGuid, "478381C5-585F-4264-B373-DBB1EA596ECA")).toMatchObject({ name: "Wolf", ref: "Enemy_Wildlife_Wolf_T2" });
  // the same template twice (the server's catalog and a local one): once
  expect(creatureOptions([...CATALOG, { guid: CATALOG[0].guid, name: "Enemy_Wildlife_Wolf_T2", display: "Wolf (local)" }], "guid").filter((x) => x.ref === "Enemy_Wildlife_Wolf_T2").length).toBe(1);
});

test("editing an existing entry shows the stored id's name; the template name is only the box's hover title", () => {
  const h = renderToStaticMarkup(<CreaturePickerView id="what" value="Enemy_Fell_Wispwyvern" onChange={noop} rows={CATALOG} has />);
  expect(h.match(/<input[^>]*>/)![0]).toContain('value="Fell Wispwyvern"');
  expect(h).toContain('role="combobox"');
  expect(h.match(/<input[^>]*>/)![0]).toContain('title="Enemy_Fell_Wispwyvern"');
  expect(h).toContain('<span id="what-ref" hidden="">Enemy_Fell_Wispwyvern</span>');
  expect(h).not.toContain("ka-pick-id");
  expect(h).toContain("level 25");
  expect(h).toContain("boss");
  // the chosen creature's tile beside the box: a boss has the boss edge
  expect(h).toMatch(/class="ka-tile ka-edge-boss ka-icon-none"/);
});

test("a stored creature without a display name is drawn as a guess, its template name only in the hover title", () => {
  const open = renderToStaticMarkup(<CreaturePickerView id="what" value="Enemy_Scavenger_Melee_T1" onChange={noop} rows={CATALOG} has />);
  expect(open.match(/<input[^>]*>/)![0]).toContain('value="Scavenger Melee (T1)"');
  expect(open.match(/<input[^>]*>/)![0]).toContain("ka-name-guess");
  expect(open.match(/<input[^>]*>/)![0]).toMatch(/title="[^"]*\nEnemy_Scavenger_Melee_T1"/);
  expect(open).toContain('<span id="what-ref" hidden="">Enemy_Scavenger_Melee_T1</span>');
  expect(open).not.toContain("ka-pick-id");
});

test("no catalog (an older Kiln.Admin, a moderator without the op): today's text box, with a hint that says why", () => {
  const h = renderToStaticMarkup(<CreaturePickerView id="what" value="Enemy_Wildlife_Wolf_T2" onChange={noop} rows={[]} has={false} />);
  const box = h.match(/<input[^>]*>/)![0];
  expect(box).not.toContain('role="combobox"');
  expect(box).toContain('value="Enemy_Wildlife_Wolf_T2"');
  expect(box).toContain('placeholder="Variant id or template name"');
  expect(h).toContain("This server doesn&#x27;t list its creatures");
  // the catalog op is there but still loading: a picker, not the fallback
  expect(renderToStaticMarkup(<CreaturePickerView value="" onChange={noop} rows={[]} has loading />)).toContain('role="combobox"');
  // no op, but the page brought its own list (the Spawn page: a local catalog, the types the server has seen)
  expect(renderToStaticMarkup(<CreaturePickerView value="" onChange={noop} rows={CATALOG} has={false} by="guid" />)).toContain('role="combobox"');
});
