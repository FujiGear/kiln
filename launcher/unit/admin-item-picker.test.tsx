// The item picker's rows (src/admin/pick/ItemPicker.tsx) from item_search's hits: the name players see, the debug name
// and number in small text, the category, the level range, the rarity as a word and a colour, the icon's key; an older
// Kiln.Admin's hit (no category, no rarity) as before.   bun test unit/admin-item-picker.test.tsx
import { expect, test } from "bun:test";
import { renderToStaticMarkup } from "react-dom/server";
import { EntityPicker } from "../src/admin/pick/EntityPicker";
import { categoryLabel, itemOptions, itemTags, rarityTone, rawItemId } from "../src/admin/pick/ItemPicker";
import type { ItemHit } from "../src/admin/types";

const SWORD: ItemHit = { id: 328060575, name: "Iron Sword", debug: "Weapon_Sword_T2", gear: true, category: "Weapons", rarity: "Rare", maxStack: 1, levelMin: 5, levelMax: 12, blueprint: false };
const LOGS: ItemHit = { id: 471823515, name: "Wood Logs", debug: "Material_T1_Wood_Logs", gear: false, category: "Materials", rarity: "Common", maxStack: 500, levelMin: 0, levelMax: 0, blueprint: false };
const OLD: ItemHit = { id: 1588514360, name: "Test Sword T1", gear: true };

test("a row: the name, the debug name and number in small text, category, level, rarity (a word and a colour), the icon's key", () => {
  const [sword, logs] = itemOptions([SWORD, LOGS]);
  expect(sword).toMatchObject({ id: "328060575", name: "Iron Sword", sub: "Weapon_Sword_T2 · #328060575", tone: "ka-rarity-rare", icon: "Weapon_Sword_T2" });
  expect(sword.tags?.map((g) => g.label)).toEqual(["Weapons", "level 5–12", "Rare"]);
  expect(logs).toMatchObject({ id: "471823515", name: "Wood Logs", tone: "ka-rarity-common", icon: "Material_T1_Wood_Logs" });
  expect(logs.tags?.map((g) => g.label)).toEqual(["Materials", "stacks to 500"]);
  expect(sword.data).toMatchObject({ id: 328060575, gear: true });
});

test("a hit of an older Kiln.Admin (no category, no rarity, no debug name) reads as before: gear or stacks", () => {
  const [o] = itemOptions([OLD, { id: 7, name: "Twigs", gear: false }]);
  expect(o).toMatchObject({ id: "1588514360", name: "Test Sword T1", sub: "#1588514360", icon: null });
  expect(o.tone).toBeUndefined();
  expect(o.tags?.map((g) => g.label)).toEqual(["gear"]);
  expect(itemTags({ id: 7, name: "Twigs", gear: false }).map((g) => g.label)).toEqual(["stacks"]);
});

test("a mod's item shows the name its mod gave it; stored by debug name where a registry wants that", () => {
  const mod = new Map([["Kiln_Sample_FrostShard", "Frost Shard"]]);
  const [o] = itemOptions([{ id: 9, name: "Kiln_Sample_FrostShard", gear: false }], mod, "name");
  expect(o).toMatchObject({ id: "Kiln_Sample_FrostShard", name: "Frost Shard", sub: "Kiln_Sample_FrostShard · #9", icon: "Kiln_Sample_FrostShard" });
  // a hit without a debug name cannot be stored by name: left out
  expect(itemOptions([OLD], new Map(), "name")).toEqual([]);
  expect(itemOptions([SWORD], new Map(), "name")[0].id).toBe("Weapon_Sword_T2");
});

test("categories and rarities the game adds later show as they are; a number is no name", () => {
  expect(categoryLabel("FishingRod")).toBe("Fishing rods");
  expect(categoryLabel("SiegeEngine")).toBe("Siege Engine");
  expect(rarityTone("Epic")).toBe("ka-rarity-epic");
  expect(rarityTone("Mythic")).toBeUndefined();
  expect(itemTags({ ...SWORD, category: "14", rarity: "9" }).map((g) => g.label)).toEqual(["gear", "level 5–12"]);
  expect(itemTags({ ...LOGS, blueprint: true }).map((g) => g.label)).toContain("blueprint");
});

test("a typed item number is taken with or without its #; a name is not an id", () => {
  expect(rawItemId("#471823515")).toBe("471823515");
  expect(rawItemId(" 471823515 ")).toBe("471823515");
  expect(rawItemId("12")).toBeNull();
  expect(rawItemId("Wood Logs")).toBeNull();
});

test("in the list a row carries its icon, its facts and its colour", () => {
  const options = itemOptions([SWORD, LOGS]);
  const h = renderToStaticMarkup(<EntityPicker id="give" value="328060575" selected={options[0]} onChange={() => {}} options={options} ranked defaultOpen renderIcon={(o) => <i data-icon={o.icon ?? ""} />} />);
  expect(h.match(/<input[^>]*>/)![0]).toContain('value="Iron Sword"');
  expect(h.match(/<input[^>]*>/)![0]).toContain("ka-rarity-rare");
  expect(h).toContain('data-icon="Weapon_Sword_T2"');
  expect(h).toMatch(/class="ka-pick-name ka-rarity-rare">Iron Sword</);
  expect(h).toContain("Weapons");
  expect(h).toContain("Weapon_Sword_T2 · #328060575");
});
