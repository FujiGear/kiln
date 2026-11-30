// The entry picker's rows (src/admin/pick/EntryPicker.tsx): content entries (content_search) and game data entries
// (gamedata_search) found by name and listed in groups by kind, instead of typing an id.
//   bun test unit/admin-entry-picker.test.tsx
import { expect, test } from "bun:test";
import { renderToStaticMarkup } from "react-dom/server";
import { EntityPicker } from "../src/admin/pick/EntityPicker";
import { entryKey, entryOptions, gameDataHit, parseEntryKey, type EntryHit } from "../src/admin/pick/EntryPicker";

// content_search of 0.2.0-dev.31.35 says what an entry is to a player (display, item, icon, rarity, category); the
// first row is such a hit, the others an older Kiln.Admin's (and kinds nobody has a display name for)
const HITS: EntryHit[] = [
  { kind: "items", id: "0x138dce9f", name: "Test_Weapon_Sword_T2", modified: true, display: "Iron Sword", item: 328060575, icon: "Test_Weapon_Sword_T2", rarity: "Rare", category: "Weapons", gear: true },
  { kind: "items", id: "0x5eaece38", name: "Test_Weapon_Sword_T1" },
  { kind: "recipes", id: "0x9d12c556", name: "Recipe_Test_Weapon_Sword_T1", display: "Bronze Sword", item: 1588514360, icon: "Test_Weapon_Sword_T1", rarity: "Common", category: "Weapons", gear: true },
  { kind: "templates", id: "0x00001000", name: "template_test_A", guid: "478381c5-585f-4264-b373-dbb1ea596eca", clone: true },
];
const label = (k: string) => ({ items: "Items", recipes: "Recipes", templates: "Templates" })[k] ?? k;

test("a row per entry leads with the name players see; the debug name and id are its ref (never drawn); its kind is the group", () => {
  const o = entryOptions(HITS, label);
  expect(o.map((x) => [x.group, x.name, x.guess, x.ref])).toEqual([
    ["Items", "Iron Sword", false, "Test_Weapon_Sword_T2 · 0x138dce9f"],
    // nobody has a name for it (an older Kiln.Admin): a readable guess, marked; never the debug name as the name
    ["Items", "Test Weapon Sword (T1)", true, "Test_Weapon_Sword_T1 · 0x5eaece38"],
    // a recipe is named after what it makes
    ["Recipes", "Bronze Sword", false, "Recipe_Test_Weapon_Sword_T1 · 0x9d12c556"],
    ["Templates", "Template Test A", true, "template_test_A · 0x00001000"],
  ]);
  // its facts: a category and a rarity (the word and the colour), what is changed or added by a mod
  expect(o[0].tags?.map((g) => g.label)).toEqual(["Weapons", "Rare", "changed"]);
  expect(o[0].tone).toBe("ka-rarity-rare");
  expect(o[2].tags?.map((g) => g.label)).toEqual(["Weapons", "Common"]);
  expect(o[3].tags?.map((g) => g.label)).toEqual(["clone"]);
  expect(o[1].tags).toEqual([]);
  // an item's icon is its own; a recipe shows the icon of the item it makes; other kinds have none (their kind's glyph)
  expect(o[0].icon).toBe("Test_Weapon_Sword_T2");
  expect(o[1].icon).toBe("Test_Weapon_Sword_T1");
  expect(o[2].icon).toBe("Test_Weapon_Sword_T1");
  expect(o[3].icon).toBeNull();
  // found by GUID too
  expect(o[3].keywords).toContain("478381c5");
  // the host's game names (the launcher's own, in the UI language) come first: by the item's number, a recipe's by its result's
  const game = { items: { "328060575": "Eisenschwert", "1588514360": "Bronzeschwert" } };
  expect(entryOptions(HITS, label, { game }).map((x) => x.name)).toEqual(["Eisenschwert", "Bronzeschwert", "Bronzeschwert", "Template Test A"]);
});

test("a creature template is called what the creature catalog calls it", () => {
  const [o] = entryOptions([{ kind: "templates", id: "0x00001000", name: "Enemy_Wildlife_Wolf_T2", display: "Wolf" }], label);
  expect(o).toMatchObject({ name: "Wolf", guess: false, ref: "Enemy_Wildlife_Wolf_T2 · 0x00001000" });
});

test("game data rows keep the server's name through selection and fall back for older servers or derived names", () => {
  const row = { section: "buffs", id: "0x7", name: "Mod_Buff_7", displayName: "Inner Flame" };
  const [named] = entryOptions([gameDataHit(row)], label);
  expect(named).toMatchObject({ id: "buffs/Mod_Buff_7", name: "Inner Flame", guess: false });
  expect(entryOptions([named.data!], label)[0].name).toBe("Inner Flame");
  for (const hit of [gameDataHit({ ...row, displayNameDerived: true }), gameDataHit({ ...row, displayName: undefined })]) {
    expect(entryOptions([hit], label)[0]).toMatchObject({ name: "Mod Buff 7", guess: true });
  }
});

test("an entry is stored with its kind: the same name in two registries is two entries", () => {
  expect(entryKey("items", "Test_Weapon_Sword_T2")).toBe("items/Test_Weapon_Sword_T2");
  expect(entryOptions(HITS, label)[0].id).toBe("items/Test_Weapon_Sword_T2");
  expect(parseEntryKey("recipes/Recipe_Test_Weapon_Sword_T1", "items")).toEqual({ kind: "recipes", name: "Recipe_Test_Weapon_Sword_T1" });
  // a raw name or id typed without a kind goes to the kind the page is on
  expect(parseEntryKey("0x138dce9f", "items")).toEqual({ kind: "items", name: "0x138dce9f" });
  expect(parseEntryKey("Some/Name", "loot", ["items", "loot"])).toEqual({ kind: "loot", name: "Some/Name" });
  expect(parseEntryKey("", "items")).toBeNull();
});

test("the list shows the groups by kind; a guessed name is drawn as a guess, a real one plain", () => {
  const options = entryOptions(HITS, label);
  const h = renderToStaticMarkup(<EntityPicker id="entry" value="" onChange={() => {}} options={options} ranked defaultOpen />);
  expect(h).toContain('aria-label="Items"');
  expect(h).toContain('aria-label="Recipes"');
  expect(h).toContain('aria-label="Templates"');
  expect((h.match(/role="option"/g) ?? []).length).toBe(4);
  expect(h).toMatch(/class="ka-pick-name ka-rarity-rare">Iron Sword</);
  expect(h).toMatch(/class="ka-pick-name ka-name-guess" title="[^"]*internal name[^"]*">Test Weapon Sword \(T1\)</);
  // the debug name is there, but only as the row's hover title (after the guess note) and its description, never drawn
  expect(h).toMatch(/<button[^>]*title="Test_Weapon_Sword_T1 · 0x5eaece38"[^>]*aria-describedby="entry-opt-1-ref"/);
  expect(h).toMatch(/class="ka-pick-name ka-name-guess" title="[^"]*internal name[^"]*\nTest_Weapon_Sword_T1 · 0x5eaece38"/);
  expect(h).toContain('<span id="entry-opt-1-ref">Test_Weapon_Sword_T1 · 0x5eaece38</span>');
  expect(h).not.toMatch(/<small[^>]*>[^<]*Test_Weapon_Sword_T1/);
  expect(h).not.toMatch(/class="ka-pick-name[^"]*"[^>]*>Test_Weapon_Sword_T1</);
});
