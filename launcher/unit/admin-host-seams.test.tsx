// The host seams of 0.2.0-dev.32.17 (Kilnwarden's KILN-ASK 5, so it can drop its DOM bridge):
//   - AdminHost.creatureBrowse: a "Browse" button in every creature picker's row where the host gives a browser, none
//     where it does not (the launcher); the answer as the picker stores it (src/admin/pick/CreaturePicker.tsx browseAnswer);
//   - AdminHost.mapSpotItems: the host's entries for the map's "This spot" menu (src/admin/map/hostSpot.ts).
// Clicks, the forms' own state and the ops that go out: tests/admin-host-seams.spec.ts.   bun test unit/admin-host-seams.test.tsx
import { afterEach, expect, test } from "bun:test";
import { renderToStaticMarkup } from "react-dom/server";
import { configureAdmin, type AdminCreatureBrowseResult, type AdminMapSpot } from "../src/api/admin";
import { hostSpotEntries, mapSpotOf } from "../src/admin/map/hostSpot";
import { CreaturePickerView, browseAnswer, type CreatureRow } from "../src/admin/pick/CreaturePicker";

const ROWS: CreatureRow[] = [
  { guid: "478381c5-585f-4264-b373-dbb1ea596eca", name: "Enemy_Wildlife_Wolf_T2", display: "Wolf", kind: "wildlife", level: 5, levelMax: 30 },
  { guid: "5d1f2a0c-1111-4222-8333-444455556666", name: "Enemy_Fell_Wispwyvern", display: "Fell Wispwyvern", kind: "enemy", level: 25, boss: true },
];
const noop = () => {};
const browse = async (): Promise<AdminCreatureBrowseResult | null> => null;

afterEach(() => configureAdmin({ transport: null }));

const answer = (a: Partial<AdminCreatureBrowseResult>): AdminCreatureBrowseResult => ({ template: "", guid: "", ...a });

test("Browse is in the picker's row only where the host has a creature browser", () => {
  const without = renderToStaticMarkup(<CreaturePickerView id="what" value="" onChange={noop} rows={ROWS} has />);
  expect(without).not.toContain("ka-browsebtn");
  expect(without).not.toContain(">Browse<");

  configureAdmin({ transport: null, host: { creatureBrowse: browse } });
  const h = renderToStaticMarkup(<CreaturePickerView id="what" value="Enemy_Wildlife_Wolf_T2" onChange={noop} rows={ROWS} has />);
  const box = h.slice(h.indexOf('class="ka-pick-box"'));
  // in the box's row, after the picker's own "#" button
  expect(box.indexOf("ka-browsebtn")).toBeGreaterThan(box.indexOf("ka-pick-mode"));
  expect(h).toContain('title="Browse all creatures and pick one"');
  expect(h).toMatch(/<button[^>]*class="k-btn k-btn-s ka-browsebtn"[^>]*>.*Browse<\/button>/);
  // the Spawn page's picker (by GUID) has it too, and so has the plain text box where there is no catalog
  expect(renderToStaticMarkup(<CreaturePickerView id="spawn-what" by="guid" value="" onChange={noop} rows={ROWS} has />)).toContain("ka-browsebtn");
  const raw = renderToStaticMarkup(<CreaturePickerView value="Enemy_Wildlife_Wolf_T2" onChange={noop} rows={[]} has={false} />);
  expect(raw).toContain('data-mode="raw"');
  expect(raw).toContain("ka-browsebtn");
  // a disabled picker has a disabled Browse
  const off = renderToStaticMarkup(<CreaturePickerView value="" onChange={noop} rows={ROWS} has disabled />);
  expect(off.match(/<button[^>]*ka-browsebtn[^>]*>/)![0]).toContain('disabled=""');
  expect(h.match(/<button[^>]*ka-browsebtn[^>]*>/)![0]).not.toContain("disabled");
});

test("the answer as a picker stores it: by template name, or by GUID on the Spawn page", () => {
  const wolf = answer({ template: "Enemy_Wildlife_Wolf_T2", guid: "478381c5-585f-4264-b373-dbb1ea596eca" });
  expect(browseAnswer(wolf, "name", ROWS, false)).toEqual({ id: "Enemy_Wildlife_Wolf_T2", row: ROWS[0], strength: null });
  expect(browseAnswer(wolf, "guid", ROWS, false)).toEqual({ id: "478381c5-585f-4264-b373-dbb1ea596eca", row: ROWS[0], strength: null });
  // one of the two left empty: the other is looked up in the catalog (any case)
  expect(browseAnswer(answer({ guid: "5D1F2A0C-1111-4222-8333-444455556666" }), "name", ROWS, false).id).toBe("Enemy_Fell_Wispwyvern");
  expect(browseAnswer(answer({ template: "enemy_fell_wispwyvern" }), "guid", ROWS, false).id).toBe("5d1f2a0c-1111-4222-8333-444455556666");
  // a creature the catalog does not have (a mod's variant the host knows): stored as given, with no row
  expect(browseAnswer(answer({ template: "kiln:frost_wolf", guid: "7f3b4c2e-1111-4222-8333-444455556666" }), "name", ROWS, false)).toEqual({ id: "kiln:frost_wolf", row: undefined, strength: null });
  // neither one usable: nothing to store (the picker keeps its creature)
  expect(browseAnswer(answer({ guid: "00000000-0000-0000-0000-000000000000" }), "name", ROWS, false).id).toBeNull();
  expect(browseAnswer(answer({}), "guid", ROWS, false).id).toBeNull();
});

test("Spawn's Browse resolves a template name in the GUID field to the catalog's template GUID", () => {
  const scorpion: CreatureRow = { guid: "6e2a3b1d-1111-4222-8333-444455556666", name: "Enemy_Test_Flaming_Scorpion", display: "Flaming Scorpion" };
  for (const a of [
    answer({ template: scorpion.name, guid: scorpion.name }),
    answer({ guid: scorpion.name.toUpperCase() }),
    answer({ template: scorpion.name.toUpperCase(), guid: "not-a-guid" }),
    answer({ template: scorpion.name, guid: scorpion.guid.replaceAll("-", "") }),
    answer({ template: scorpion.name }),
  ]) {
    expect(browseAnswer(a, "guid", [scorpion], false)).toEqual({ id: scorpion.guid, row: scorpion, strength: null });
  }
  // A browser can know a template the picker's catalog has not loaded yet.
  expect(browseAnswer(answer({ guid: scorpion.guid }), "guid", [], false)).toEqual({ id: scorpion.guid, row: undefined, strength: null });
});

test("Spawn's Browse never replaces the selection with a name or an unusable catalog GUID", () => {
  for (const a of [answer({ guid: "Enemy_Unknown" }), answer({ template: ROWS[0].name, guid: "not-a-guid" })]) {
    const rows = [{ ...ROWS[0], guid: "not-a-guid" }];
    expect(browseAnswer(a, "guid", rows, false)).toEqual({ id: null, row: undefined, strength: null });
  }
});

test("Spawn's Browse takes the template name as written first and never guesses between two creatures of one name", () => {
  const lower: CreatureRow = { guid: "11111111-1111-4111-8111-111111111111", name: "enemy_twin", display: "Twin" };
  const upper: CreatureRow = { guid: "22222222-2222-4222-8222-222222222222", name: "Enemy_Twin", display: "Twin" };
  for (const rows of [[lower, upper], [upper, lower]]) {
    // written exactly as one row has it: that row, whichever comes first
    expect(browseAnswer(answer({ template: "Enemy_Twin", guid: "Enemy_Twin" }), "guid", rows, false)).toEqual({ id: upper.guid, row: upper, strength: null });
    expect(browseAnswer(answer({ guid: "enemy_twin" }), "guid", rows, false).id).toBe(lower.guid);
    // in neither row's case: two creatures, so no guess
    expect(browseAnswer(answer({ template: "ENEMY_TWIN", guid: "ENEMY_TWIN" }), "guid", rows, false).id).toBeNull();
  }
  // one name, two GUIDs (the server's catalog and a page's own list): no guess, and the GUID field's name does not
  // decide it either
  const other: CreatureRow = { guid: "33333333-3333-4333-8333-333333333333", name: "Enemy_Twin" };
  const solo: CreatureRow = { guid: "44444444-4444-4444-8444-444444444444", name: "Enemy_Solo" };
  expect(browseAnswer(answer({ template: "Enemy_Twin" }), "guid", [upper, other], false).id).toBeNull();
  expect(browseAnswer(answer({ template: "Enemy_Twin", guid: "Enemy_Solo" }), "guid", [upper, other, solo], false).id).toBeNull();
  // the same creature twice (in two lists, its GUID in another case) is one creature
  expect(browseAnswer(answer({ template: "Enemy_Twin" }), "guid", [upper, { ...upper, guid: upper.guid.toUpperCase() }], false).id).toBe(upper.guid);
  // a display name is never looked up, shared or not
  expect(browseAnswer(answer({ template: "Twin", guid: "Twin" }), "guid", [lower, solo], false).id).toBeNull();
  // a GUID in the answer is taken as it is, whatever the names say
  expect(browseAnswer(answer({ template: "Enemy_Twin", guid: other.guid }), "guid", [upper, other], false)).toEqual({ id: other.guid, row: other, strength: null });
});

test("level, health and damage: set, back to the game's value (null), or left as they are (absent); only where the form has them", () => {
  const a = answer({ template: "Enemy_Wildlife_Wolf_T2", guid: "", level: 30, health: 2.5, damage: null });
  expect(browseAnswer(a, "name", ROWS, true).strength).toEqual({ level: 30, health: 2.5, damage: null });
  expect(browseAnswer(a, "name", ROWS, false).strength).toBeNull();
  // absent keys stay out (the form keeps its own); no number that is not finite goes in
  expect(browseAnswer(answer({ template: "x", level: 12 }), "name", ROWS, true).strength).toEqual({ level: 12 });
  expect(browseAnswer(answer({ template: "x", level: Number.NaN, health: Number.POSITIVE_INFINITY, damage: "3" as unknown as number }), "name", ROWS, true).strength).toEqual({});
  // no Kiln-side ceiling: what the host's tier says goes into the form, which checks it when it is saved
  expect(browseAnswer(answer({ template: "x", level: 250, health: 100, damage: 20 }), "name", ROWS, true).strength).toEqual({ level: 250, health: 100, damage: 20 });
});

test("a spot as the host is given it: x and z, the ground's height only where it is known", () => {
  expect(mapSpotOf({ x: 120.5, z: -40.1, y: 63.4 })).toEqual({ x: 120.5, z: -40.1, ground: 63.4 });
  expect(mapSpotOf({ x: 1, z: 2, y: null })).toEqual({ x: 1, z: 2 });
  expect(mapSpotOf({ x: 1, z: 2 })).toEqual({ x: 1, z: 2 });
  expect(mapSpotOf({ x: 1, z: 2, y: Number.NaN })).toEqual({ x: 1, z: 2 });
});

test("the host's spot entries: asked with the spot; chosen, onSelect gets it; a host that throws or answers nothing adds nothing", async () => {
  expect(hostSpotEntries(undefined, { x: 1, z: 2 })).toEqual([]);
  const asked: AdminMapSpot[] = [];
  const chosen: AdminMapSpot[] = [];
  const icon = <svg data-icon="flame" />;
  const entries = hostSpotEntries((spot) => {
    asked.push(spot);
    return [
      { id: "kw-altar", label: "Place a Flame Altar here…", icon, onSelect: (s) => { chosen.push(s); } },
      { id: "", label: "No id", onSelect: () => {} },
      { id: "no-label", label: "", onSelect: () => {} },
      { id: "no-fn", label: "Nothing to do" } as never,
    ];
  }, { x: 120.5, z: -40.1, y: 63.4 });
  expect(asked).toEqual([{ x: 120.5, z: -40.1, ground: 63.4 }]);
  expect(entries.map((e) => [e.id, e.label])).toEqual([["kw-altar", "Place a Flame Altar here…"], ["host-1", "No id"]]);
  expect(entries[0].icon).toBe(icon);
  entries[0].run();
  expect(chosen).toEqual([{ x: 120.5, z: -40.1, ground: 63.4 }]);

  const logged: string[] = [];
  const log = (m: string) => { logged.push(m); };
  expect(hostSpotEntries(() => { throw new Error("boom"); }, { x: 0, z: 0 }, log)).toEqual([]);
  expect(hostSpotEntries(() => null as never, { x: 0, z: 0 }, log)).toEqual([]);
  expect(logged).toEqual(["mapSpotItems threw"]);
  // an entry whose onSelect throws, or whose promise rejects: logged, never thrown into the map
  const bad = hostSpotEntries(() => [
    { id: "throws", label: "Throws", onSelect: () => { throw new Error("no"); } },
    { id: "rejects", label: "Rejects", onSelect: () => Promise.reject(new Error("later")) },
  ], { x: 0, z: 0 }, log);
  expect(() => bad[0].run()).not.toThrow();
  bad[1].run();
  await new Promise((r) => setTimeout(r, 0));
  expect(logged).toEqual(["mapSpotItems threw", "map entry throws failed", "map entry rejects failed"]);
});
