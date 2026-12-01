// The save editor's item table (src/editor/data/items.json, launcher/scripts/gen-editor-items.py) knows the items of the game
// build players run: a save holding an item the table lacks opens read-only (src/editor/src/tauri-api.js), so after
// Enshrouded Patch #2 (0.2.0-dev.32.7) a character with a Winter Hearth item or a fishing weapon could not be edited.
// Items an older build had stay, for saves made on it.
import { expect, test } from "bun:test";
// @ts-ignore: the editor is plain JavaScript
import { items, newEntry } from "../src/editor/src/gamedata.js";

type Entry = { debug: string; en: string | null; pt: string | null; category: string; slot: string; rarity: string; maxStack: number; minLevel: number; maxLevel: number; class: string; blueprint: boolean };
const table = items as Record<string, Entry>;

test("the table has Patch #2's items, in the editor's format", () => {
  expect(table["3435927287"]).toEqual({
    debug: "Animal_Pet_Piglet_01_CozyWinterDLC", pt: "Porquin", en: "Pipsqueak", category: "BuildTools", slot: "BuildTool",
    rarity: "Common", maxStack: 1, minLevel: 0, maxLevel: 0, class: "None", blueprint: false,
  });
  expect(table["1434284689"]).toMatchObject({ debug: "Weapon_TX_2H_Bow_Fishing", en: "Ambergris Bow", category: "Weapons", slot: "RangeWeapon", rarity: "Legendary" });
  expect(table["696366572"]).toMatchObject({ debug: "Vanity_Tx_DLC_Cozy_Christmas_Helmet_BobbleHat", en: "Bobble Hat", slot: "Armour_Head" });
  expect(table["2632583590"]).toMatchObject({ debug: "Ring_TX_Fishing", en: "Rosy Pearl Ring", slot: "Armour_Ring" });
});

test("Patch #2's stack sizes, and the items it removed are kept for older saves", () => {
  expect(table["2283229289"]).toMatchObject({ debug: "Consumable_Grenade_Explosive_PowderBall_T1", maxStack: 100 }); // 20 before
  expect(table["323499580"]).toMatchObject({ debug: "Build_TerrainMaterial_T1_Road_Stone_1", maxStack: 1000 }); // 250 before
  expect(table[String(0x2b0cf1d5)].maxStack).toBe(250); // Wood Logs: unchanged
  expect(table["528166824"]).toMatchObject({ debug: "Food_T3_CritterBug_Bait" }); // removed by Patch #2
});

test("a new weapon gets a whole entry", () => {
  const e = newEntry(1434284689, 0, 1, undefined, 30);
  expect(e).toMatchObject({ itemId: 1434284689, count: 1, level: 30 });
});

test("the knowledge map names Patch #2's items and recipes", async () => {
  // @ts-ignore: plain JSON
  const map = (await import("../src/editor/data/conhecimento.json")).default as Record<string, { t: string; i?: number; c?: string; n?: string }>;
  expect(map["3435927287"]).toEqual({ t: "i", i: 3435927287, c: "BuildTools" }); // Pipsqueak
  expect(map["1434284689"]).toEqual({ t: "i", i: 1434284689, c: "Weapons" }); // Ambergris Bow
  expect(map["1696257648"]).toEqual({ t: "r", i: 1399332001, c: "Equipment" }); // Vanity_T3_moth_Chest: Mei-Yin Chen's Mothling set
  expect(map["1161920779"]).toEqual({ t: "r", i: 1140666474, c: "AnimalFood" }); // the piglet's food
  expect(map["4282132917"]).toEqual({ t: "r", i: 2276260824, c: "BuildTools" }); // a Scavenger mini-boss trophy
});
