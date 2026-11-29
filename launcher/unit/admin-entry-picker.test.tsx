// The entry picker's rows (src/admin/pick/EntryPicker.tsx): content entries (content_search) and game data entries
// (gamedata_search) found by name and listed in groups by kind, instead of typing an id.
//   bun test unit/admin-entry-picker.test.tsx
import { expect, test } from "bun:test";
import { renderToStaticMarkup } from "react-dom/server";
import { EntityPicker } from "../src/admin/pick/EntityPicker";
import { entryKey, entryOptions, parseEntryKey, type EntryHit } from "../src/admin/pick/EntryPicker";

const HITS: EntryHit[] = [
  { kind: "items", id: "0x138dce9f", name: "Test_Weapon_Sword_T2", modified: true },
  { kind: "items", id: "0x5eaece38", name: "Test_Weapon_Sword_T1" },
  { kind: "recipes", id: "0x9d12c556", name: "Recipe_Test_Weapon_Sword_T1" },
  { kind: "templates", id: "0x00001000", name: "template_test_A", guid: "478381c5-585f-4264-b373-dbb1ea596eca", clone: true },
];
const label = (k: string) => ({ items: "Items", recipes: "Recipes", templates: "Templates" })[k] ?? k;

test("a row per entry: its name, its id in small text, its kind as the group, what is changed or added by a mod", () => {
  const o = entryOptions(HITS, label);
  expect(o.map((x) => [x.group, x.name, x.sub])).toEqual([
    ["Items", "Test_Weapon_Sword_T2", "0x138dce9f"],
    ["Items", "Test_Weapon_Sword_T1", "0x5eaece38"],
    ["Recipes", "Recipe_Test_Weapon_Sword_T1", "0x9d12c556"],
    ["Templates", "template_test_A", "0x00001000"],
  ]);
  expect(o[0].tags?.map((g) => g.label)).toEqual(["changed"]);
  expect(o[3].tags?.map((g) => g.label)).toEqual(["clone"]);
  expect(o[1].tags).toEqual([]);
  // an item entry's name is the item's debug name: its icon; other kinds have none
  expect(o[0].icon).toBe("Test_Weapon_Sword_T2");
  expect(o[2].icon).toBeNull();
  // found by GUID too
  expect(o[3].keywords).toContain("478381c5");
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

test("the list shows the groups by kind", () => {
  const options = entryOptions(HITS, label);
  const h = renderToStaticMarkup(<EntityPicker id="entry" value="" onChange={() => {}} options={options} ranked defaultOpen />);
  expect(h).toContain('aria-label="Items"');
  expect(h).toContain('aria-label="Recipes"');
  expect(h).toContain('aria-label="Templates"');
  expect((h.match(/role="option"/g) ?? []).length).toBe(4);
});
