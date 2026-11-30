// Screenshots of the admin pages' pickers in every state the owner looks at (the review set of 0.2.0-dev.31.34 and
// .35: /mnt/Dongus/kiln-wave/dev31/out/picker-shots and picker-polish-shots), 1440 px and a 390 px phone. Only with
// SHOTS set; the flows themselves are tested in admin-pickers.spec.ts, the looks that must not drift in
// admin-picker-goldens.spec.ts. This file only draws them:
//   SHOTS=<dir> KILN_DEV_PORT=<port> bun x playwright test tests/admin-picker-shots.spec.ts
//   KILN_SHOT_ART=<the launcher's game art folder, e.g. ~/.local/share/kiln/editor-assets>   optional
// With KILN_SHOT_ART the shots show the game's own icons and names, read from that folder as it is and handed to the
// page by request interception (the dev server's /assets-local/editor/, where the launcher's host looks): for these
// shots only, the mock's invented items stand for real ones (their numbers from the art's own index), so the icons and
// the names of names/names.json show as they do in the launcher. Nothing is copied: the art stays in its folder, the
// shots go to SHOTS, and neither is ever in the repo. Without it: the fallback tiles and the mock's own names.
import { expect, test, type Page } from "@playwright/test";
import { existsSync, mkdirSync, readFileSync } from "node:fs";
import { join, normalize } from "node:path";
import { kapServer } from "./fixtures/kapServer";
import { installProtect } from "./fixtures/protectMock";
import type { MockWorld } from "../src/admin/mock/world";

const OUT = process.env.SHOTS ?? "";
const ART = process.env.KILN_SHOT_ART ?? "";
test.skip(!OUT, "SHOTS is not set");
test.use({ viewport: { width: 1440, height: 900 } });

const LOAD = { timeout: 30_000 };
const HARNESS = (hash: string) => `/src/admin/harness/index.html?kap=ws://kap.test/kap#/servers/lab/admin/${hash}`;
const PHONE = { width: 390, height: 844 };
type Any = any; // eslint-disable-line @typescript-eslint/no-explicit-any

// ---------------------------------------------------------------- the game's own art and names, for these shots only

interface Real { id: number; debug: string; name: string; gear: boolean; category: string; rarity: string; tier: number }

/** The item number of a GUID (Kiln.Api ItemId.FromGuidBytes: FNV-1a over the bytes as the game stores them). */
function itemId(guid: string): number {
  const h = guid.replace(/-/g, "");
  const at = (i: number) => parseInt(h.slice(i * 2, i * 2 + 2), 16);
  const bytes = [3, 2, 1, 0, 5, 4, 7, 6, 8, 9, 10, 11, 12, 13, 14, 15].map(at);
  let x = 0x811c9dc5;
  for (const b of bytes) x = Math.imul(x ^ b, 0x01000193) >>> 0;
  return x;
}

// which real items stand for the mock's families (the first debug name of each tier that matches)
const FAMILIES: [family: string, re: (t: number) => RegExp, gear: boolean, category: string][] = [
  ["Sword", (t) => new RegExp(`^Weapon_T${t}_1H_Sword`), true, "Weapons"],
  ["Axe", (t) => new RegExp(`^Weapon_T${t}_1H_Axe`), true, "Weapons"],
  ["Bow", (t) => new RegExp(`^Weapon_T${t}_2H_Bow`), true, "Weapons"],
  ["Staff", (t) => new RegExp(`^Weapon_T${t}_2H_Staff`), true, "Weapons"],
  ["Shield", (t) => new RegExp(`^Shield_T${t}_`), true, "Equipment"],
  ["Helmet", (t) => new RegExp(`^Armor_T${t}_.*_Helmet$`), true, "Equipment"],
  ["Chest Armor", (t) => new RegExp(`^Armor_T${t}_.*_Chest$`), true, "Equipment"],
  ["Pickaxe", (t) => new RegExp(`^Tool_T${t}_.*Pickaxe`, "i"), true, "Tools"],
  ["Torch", (t) => new RegExp(`^Tool_T${t}_.*Torch`, "i"), true, "Tools"],
  ["Lantern", (t) => new RegExp(`^Tool_T${t}_.*(Lantern|Glider|Hook)`, "i"), true, "Tools"],
  ["Arrow", (t) => new RegExp(`^Ammo_T${t}_Arrow`), false, "Ammunition"],
  ["Potion", (t) => new RegExp(`^_?Consumable_Potion_.*T${t}`), false, "Consumables"],
  ["Bandage", (t) => new RegExp(`^_?Consumable_.*T${t}`), false, "Consumables"],
  ["Meal", (t) => new RegExp(`^_?Food_.*T${t}`), false, "Consumables"],
  ["Ore", (t) => new RegExp(`^Material_T${t}_Ore_`), false, "Materials"],
  ["Ingot", (t) => new RegExp(`^Material_T${t}_.*(Bar|Ingot)`), false, "Materials"],
  ["Logs", (t) => new RegExp(`^Material_T${t}_Wood`), false, "Materials"],
  ["Stone", (t) => new RegExp(`^Material_T${t}_.*Stone`), false, "Materials"],
  ["Fiber", (t) => new RegExp(`^Material_T${t}_.*(Fiber|Linen|String|Fabric)`), false, "Materials"],
  ["Resin", (t) => new RegExp(`^Material_T${t}_.*(Resin|Amber|Oil|Wax)`), false, "Materials"],
  ["Rope", (t) => new RegExp(`^Material_T${t}_.*(Rope|Leather|Hide)`), false, "Materials"],
  ["Seed", (t) => new RegExp(`^Material_T${t}_.*(Seed|Sapling)`), false, "Materials"],
];
const RARITIES = ["Common", "Uncommon", "Rare", "Epic", "Legendary"];

/** The mock's fixture with real items in place of its invented ones, where the art folder names one for them. */
function realFixture(fx: Any): Any {
  const index = JSON.parse(readFileSync(join(ART, ".icon-index.json"), "utf8")) as Record<string, string>;
  const names = (JSON.parse(readFileSync(join(ART, "names", "names.json"), "utf8")) as Any).languages["en-us"].items as Record<string, string>;
  const all = Object.entries(index).map(([guid, debug]) => ({ debug, id: itemId(guid) })).filter((x) => names[String(x.id)]).sort((a, b) => a.debug.localeCompare(b.debug));
  const taken = new Set<string>();
  const real = new Map<string, Real>();  // "Sword 1" -> the real item
  for (const [family, re, gear, category] of FAMILIES) {
    for (let t = 1; t <= 5; t++) {
      const hit = all.find((x) => re(t).test(x.debug) && !taken.has(x.debug)) ?? all.find((x) => re(Math.max(1, t - 1)).test(x.debug) && !taken.has(x.debug));
      if (!hit) continue;
      taken.add(hit.debug);
      real.set(`${family} ${t}`, { ...hit, name: names[String(hit.id)], gear, category, rarity: gear ? RARITIES[t - 1] : "Common", tier: t });
    }
  }
  const out = structuredClone(fx);
  const swap = new Map<string, Real>();  // the mock's content name -> the real item
  for (const i of out.items as Any[]) {
    const m = /^Test (.+) T(\d)$/.exec(i.name);
    const r = m ? real.get(`${m[1]} ${m[2]}`) : undefined;
    const own = (out.content.names.items as Any[]).find((n) => parseInt(n.id, 16) === i.id);
    if (!r || !own) continue;
    swap.set(own.name, r);
    Object.assign(i, { id: r.id, name: r.name, debug: r.debug, gear: r.gear, category: r.category, rarity: r.rarity, maxStack: r.gear ? 1 : 100, levelMin: r.gear ? r.tier * 6 - 5 : 0, levelMax: r.gear ? r.tier * 6 : 0 });
  }
  const rename = (s: string) => { const r = swap.get(s.replace(/^Recipe_/, "")); return r ? (s.startsWith("Recipe_") ? `Recipe_${r.debug}` : r.debug) : s; };
  for (const kind of Object.keys(out.content.names)) for (const n of out.content.names[kind] as Any[]) {
    const r = kind === "items" ? swap.get(n.name) : undefined;
    n.name = rename(n.name);
    if (r) n.id = `0x${r.id.toString(16).padStart(8, "0")}`;
  }
  for (const kind of Object.keys(out.content.entries)) for (const e of out.content.entries[kind] as Any[]) {
    const r = kind === "items" ? swap.get(e.name) : undefined;
    e.name = rename(e.name);
    if (r) e.id = `0x${r.id.toString(16).padStart(8, "0")}`;
    for (const k of ["inputs", "outputs", "stacks"]) for (const st of (e[k] ?? []) as Any[]) { if (st.name) st.name = rename(st.name); if (typeof st.item === "string") st.item = rename(st.item); }
  }
  return out;
}

const SYNTHETIC = JSON.parse(readFileSync(join(import.meta.dirname, "..", "src", "admin", "mock", "fixtures", "synthetic.json"), "utf8"));
const FIXTURE = ART ? realFixture(SYNTHETIC) : null;
const TYPES: Record<string, string> = { ".webp": "image/webp", ".png": "image/png", ".json": "application/json" };

/** The game art folder behind the dev server's /assets-local/editor/, read as it is; and the fixture that names real items. */
async function art(page: Page) {
  if (!ART) return;
  await page.route("**/assets-local/editor/**", async (route) => {
    const rel = decodeURIComponent(new URL(route.request().url()).pathname.replace(/^.*\/assets-local\/editor\//, ""));
    const file = normalize(join(ART, rel));
    if (!file.startsWith(normalize(ART)) || !existsSync(file)) return route.fulfill({ status: 404, body: "" });
    await route.fulfill({ status: 200, contentType: TYPES[file.slice(file.lastIndexOf("."))] ?? "application/octet-stream", body: readFileSync(file) });
  });
  await page.route("**/assets-local/fixtures/kiln-admin.capture.json", (route) => route.fulfill({ status: 200, contentType: "application/json", body: JSON.stringify(FIXTURE) }));
}

/** A word to search for in these shots: the mock's own, or with real art the real items' (their display names). */
const Q = { sword: "sword", ore: ART ? "ore" : "ore", copper: ART ? "copper" : "ingot", bar: ART ? "bar" : "ingot", iron: ART ? "iron" : "t2" };

// ---------------------------------------------------------------- pages

/** A launcher page in mock mode. */
async function launcher(page: Page, hash: string) {
  await page.emulateMedia({ reducedMotion: "reduce" });
  await art(page);
  await page.goto(`/#/servers/lab/admin/${hash}`);
}

/** A Kilnwarden page: the web harness over a fake KAP socket, the host saying it is Kilnwarden. With real art it also
 *  has item icons and game names, as Kilnwarden will from its asset API. */
async function kilnwarden(page: Page, hash: string, setup: (world: MockWorld) => void = () => undefined) {
  await page.emulateMedia({ reducedMotion: "reduce" });
  await art(page);
  await page.addInitScript((withArt: boolean) => {
    (window as unknown as { __kilnHarnessHost: unknown }).__kilnHarnessHost = withArt ? {
      kind: "kilnwarden",
      itemIconsRoot: () => "/assets-local/editor/",
      gameNames: async () => {
        const r = await fetch("/assets-local/editor/names/names.json");
        const f = await r.json();
        return { items: f.languages["en-us"].items };
      },
    } : { kind: "kilnwarden" };
  }, !!ART);
  await kapServer(page, (world) => { if (FIXTURE) (world as unknown as { fx: unknown }).fx = structuredClone(FIXTURE); setup(world); });
  await page.goto(HARNESS(hash));
}

async function shot(page: Page, name: string) {
  mkdirSync(OUT, { recursive: true });
  await page.waitForTimeout(350);  // icons, the last frame of a list that opened
  await page.screenshot({ path: join(OUT, `${name}.png`) });
}

// ---------------------------------------------------------------- Raids, Spawners (Kilnwarden): the creature picker

test("01-04 Raids: the creature picker", async ({ page }) => {
  await kilnwarden(page, "raids", (world) => { world.run("groups_set", { name: "Wolf pack", lines: [{ what: "Enemy_Test_A_Melee", count: 3, loot: "game" }] }); });
  await page.getByRole("button", { name: "Add group" }).click(LOAD);
  const form = page.locator(".k-card", { hasText: "New group" });
  const box = form.getByRole("combobox", { name: "Creature" });
  await box.click();
  await expect(page.getByRole("listbox", { name: "Creature" })).toBeVisible(LOAD);
  await shot(page, "01-raids-group-creature-open");
  await box.fill("creature b");
  await box.press("ArrowDown");
  await shot(page, "02-raids-group-creature-wolf");
  await box.press("Enter");
  await shot(page, "03-raids-group-creature-picked");
  await form.getByRole("button", { name: "Advanced: paste a raw id" }).click();
  await shot(page, "04-raids-group-raw-id");
});

test("05-06 Spawners: the creature picker", async ({ page }) => {
  await kilnwarden(page, "spawners");
  const summon = page.locator(".k-card", { hasText: "Summon now" });
  await summon.getByRole("combobox", { name: "Creature" }).click(LOAD);
  await expect(page.getByRole("listbox", { name: "Creature" })).toBeVisible(LOAD);
  await shot(page, "05-spawners-summon-creature-open");
  await page.keyboard.press("Escape");
  await page.getByRole("button", { name: "Add spawner" }).click();
  const form = page.locator(".k-card", { hasText: "New spawner" });
  const box = form.getByRole("combobox", { name: "Creature" });
  await box.fill("creature");
  await box.press("ArrowDown");
  await box.press("ArrowDown");
  await shot(page, "06-spawners-new-creature-search");
});

test("07-08 Spawn (launcher): the creature picker", async ({ page }) => {
  await launcher(page, "spawn");
  const box = page.getByRole("combobox", { name: "Creature" });
  await box.click(LOAD);
  await expect(page.getByRole("listbox")).toBeVisible(LOAD);
  await shot(page, "07-spawn-creature-open");
  await box.fill("creature a");
  await box.press("ArrowDown");
  await shot(page, "08-spawn-creature-wolf");
});

test("10-14 Players > Give an item", async ({ page }) => {
  await launcher(page, "players");
  const box = page.getByRole("combobox", { name: "Give an item" });
  await expect(box).toBeVisible(LOAD);
  await box.fill(Q.sword);
  await expect(page.getByRole("listbox").getByRole("option").first()).toBeVisible(LOAD);
  await shot(page, "10-players-give-item-sword");
  await box.fill(Q.bar);
  await expect(page.getByRole("listbox").getByRole("option").first()).toBeVisible(LOAD);
  await shot(page, "11-players-give-item-bar");
  await box.fill(Q.iron);
  await expect(page.getByRole("listbox").getByRole("option").first()).toBeVisible(LOAD);
  await shot(page, "12-players-give-item-iron");
  await box.fill(Q.sword);
  await page.getByRole("listbox").getByRole("option").nth(2).click(LOAD);
  await page.getByRole("group", { name: "Amount" }).getByRole("button", { name: "More: Amount" }).click();
  await page.getByRole("group", { name: "Amount" }).getByRole("button", { name: "More: Amount" }).click();
  await page.getByRole("radiogroup", { name: "Rarity" }).getByRole("radio", { name: "Rare", exact: true }).click();
  await page.mouse.move(700, 620);
  await shot(page, "13-players-give-item-picked");
  await page.getByRole("button", { name: "Advanced: paste a raw id" }).first().click();
  await shot(page, "14-players-give-item-raw-id");
});

test("15-17 Items: rows and the detail", async ({ page }) => {
  await launcher(page, "items");
  const box = page.getByRole("textbox", { name: "Search items" });
  await box.fill(Q.sword, LOAD);
  await expect(page.getByRole("row").nth(1)).toBeVisible(LOAD);
  await shot(page, "15-items-rows-sword");
  await box.fill(Q.copper);
  await expect(page.getByRole("row").nth(1)).toBeVisible(LOAD);
  await shot(page, "16-items-rows-copper");
  await page.getByRole("row").nth(2).click();
  await shot(page, "17-items-detail");
});

test("20-24 Content > Look up", async ({ page }) => {
  await launcher(page, "content");
  const box = page.getByRole("combobox", { name: "Look up" });
  await expect(box).toBeVisible(LOAD);
  await box.fill(Q.sword);
  const list = page.getByRole("listbox");
  await expect(list.getByRole("option").first()).toBeVisible(LOAD);
  await shot(page, "20-content-entry-picker-sword");
  await box.fill(Q.copper);
  await expect(list.getByRole("option").first()).toBeVisible(LOAD);
  await shot(page, "20b-content-entry-picker-copper");
  await box.fill(Q.sword);
  await expect(list.getByRole("group", { name: "Items" }).getByRole("option").first()).toContainText(/sword/i, LOAD);
  await list.getByRole("group", { name: "Items" }).getByRole("option").nth(2).click();
  await expect(page.getByRole("row", { name: /^rarity/ })).toBeVisible(LOAD);
  await page.locator(".ka-entry").scrollIntoViewIfNeeded();
  await shot(page, "21-content-item-fields");
  const rarity = page.getByRole("row", { name: /^rarity/ });
  await rarity.scrollIntoViewIfNeeded();
  await page.mouse.wheel(0, 260);
  await shot(page, "22-content-item-fields-enums");
  await rarity.getByRole("radio", { name: (await rarity.getByRole("radio", { checked: true }).innerText()) === "Epic" ? "Legendary" : "Epic", exact: true }).click();
  await expect(rarity.getByRole("button", { name: "Reset" })).toBeVisible(LOAD);
  await shot(page, "23-content-item-field-changed");
  await page.locator(".ka-page").evaluate((el) => el.scrollTo(0, 0));
  await page.locator(".k-toasts .k-toast").first().waitFor({ state: "detached", timeout: 15_000 }).catch(() => undefined);
  await box.fill(Q.sword);
  await expect(list.getByRole("group", { name: "Recipes" }).getByRole("option").first()).toContainText(/sword/i, LOAD);
  await list.getByRole("group", { name: "Recipes" }).getByRole("option").nth(2).click();
  await expect(page.getByRole("group", { name: "Needs" })).toBeVisible(LOAD);
  await page.getByRole("group", { name: "Needs" }).scrollIntoViewIfNeeded();
  await shot(page, "24-content-recipe-ingredients");
  await page.getByRole("row", { name: /^craftingDuration/ }).getByRole("button", { name: /^More:/ }).click();
  await expect(page.getByRole("row", { name: /^craftingDuration/ }).getByRole("button", { name: "Reset" })).toBeVisible(LOAD);
  await shot(page, "24b-content-recipe-changed");
});

test("25-27 Game data", async ({ page }) => {
  await launcher(page, "gamedata");
  const box = page.getByRole("combobox", { name: "Search" });
  await box.click(LOAD);
  await expect(page.getByRole("listbox").getByRole("option").first()).toBeVisible(LOAD);
  await shot(page, "25-gamedata-picker");
  await page.keyboard.press("Escape");
  await page.getByRole("radiogroup", { name: "Section" }).getByRole("radio", { name: "templates" }).click();
  await page.getByRole("table", { name: "Entries" }).getByRole("row").nth(1).click(LOAD);
  await expect(page.getByRole("row", { name: /^Health\.max/ })).toBeVisible(LOAD);
  await shot(page, "26-gamedata-template-rows");
  await page.getByRole("row", { name: /^Health\.max/ }).getByRole("button", { name: "More: Health.max" }).click();
  await expect(page.getByRole("row", { name: /^Health\.max/ }).getByRole("button", { name: "Reset" })).toBeVisible(LOAD);
  await shot(page, "27-gamedata-template-changed");
});

test("30-32 Permissions: nodes and players", async ({ page }) => {
  await launcher(page, "permissions");
  const node = page.getByRole("combobox", { name: "Node" }).first();
  await node.click(LOAD);
  await expect(page.getByRole("listbox").getByRole("option").first()).toBeVisible(LOAD);
  await shot(page, "30-permissions-node-picker");
  await node.fill("claim");
  await shot(page, "31-permissions-node-search");
  await page.keyboard.press("Escape");
  await page.getByRole("tab", { name: /^Players/ }).click();
  await page.getByRole("combobox", { name: /Open a player/ }).click(LOAD);
  await expect(page.getByRole("listbox").getByRole("option").first()).toBeVisible(LOAD);
  await shot(page, "32-permissions-player-picker");
});

test("33-36 Zones: where a player stands, owners, the map", async ({ page }) => {
  await launcher(page, "zones");
  await expect(page.getByRole("group", { name: "Where a player stands" })).toBeVisible(LOAD);
  await page.getByRole("group", { name: "Where a player stands" }).getByRole("button").first().hover();
  await shot(page, "33-zones-player-picker");
  await page.getByRole("combobox", { name: "Add an owner by SteamID64" }).click();
  await expect(page.getByRole("listbox").getByRole("option").first()).toBeVisible(LOAD);
  await shot(page, "34-zones-owner-picker");
  await page.keyboard.press("Escape");
  await page.getByRole("button", { name: "Pick on the map" }).click();
  const dialog = page.getByRole("dialog", { name: /Pick a spot on the map/ });
  const map = dialog.locator(".ka-map.leaflet-container");
  await expect(map).toBeVisible(LOAD);
  await page.waitForTimeout(900);
  await shot(page, "35-zones-pick-on-map-dialog");
  const b = (await map.boundingBox())!;
  await page.mouse.click(b.x + b.width / 2, b.y + b.height / 2, { button: "right" });
  await expect(dialog.locator(".ka-map-menu")).toBeVisible(LOAD);
  await shot(page, "36-zones-pick-on-map-menu");
});

test("37-38 Teams: the form, a member", async ({ page }) => {
  await kilnwarden(page, "teams", (world) => installProtect(world));
  await page.getByRole("button", { name: "New team" }).click(LOAD);
  await expect(page.getByRole("radiogroup", { name: "Colour" })).toBeVisible(LOAD);
  await shot(page, "37-teams-new-team");
  await page.getByRole("combobox", { name: "Add by SteamID64" }).click();
  await expect(page.getByRole("listbox").getByRole("option").first()).toBeVisible(LOAD);
  await shot(page, "38-teams-member-picker");
});

test("39-41 Bases: a base's owner and founder, a lock", async ({ page }) => {
  await kilnwarden(page, "bases", (world) => installProtect(world));
  await page.getByRole("row", { name: /Brannoc's hall/ }).getByRole("button", { name: "Edit" }).click(LOAD);
  const base = page.locator(".k-card", { hasText: "Base Brannoc's hall" });
  await base.getByRole("combobox", { name: "Owner team" }).click();
  await expect(page.getByRole("listbox").getByRole("option").first()).toBeVisible(LOAD);
  await shot(page, "39-bases-edit");
  await page.keyboard.press("Escape");
  await base.getByRole("combobox", { name: "Founder" }).click();
  await expect(page.getByRole("listbox").getByRole("option").first()).toBeVisible(LOAD);
  await shot(page, "40-bases-founder-picker");
  await page.keyboard.press("Escape");
  await base.getByRole("button", { name: "Cancel" }).click();
  await page.getByRole("button", { name: "Lock an object" }).click();
  const lock = page.locator(".k-card", { has: page.getByRole("heading", { name: "Lock an object" }) });
  await lock.getByRole("group", { name: "World chests near" }).getByRole("button", { name: /Brannoc/ }).click();
  await expect(lock.locator(".ka-nearby-list")).toBeVisible(LOAD);
  await lock.locator(".ka-nearby-list").getByRole("button").nth(1).click();
  await lock.locator(".ka-nearby").scrollIntoViewIfNeeded();
  await shot(page, "41-bases-lock-object");
});

// ---------------------------------------------------------------- a phone (390 px), as Kilnwarden hosts the pages

test.describe("a phone", () => {
  test.use({ viewport: PHONE });

  test("50 Raids: the creature picker is a sheet", async ({ page }) => {
    await kilnwarden(page, "raids", (world) => { world.run("groups_set", { name: "Wolf pack", lines: [{ what: "Enemy_Test_A_Melee", count: 3, loot: "game" }] }); });
    await page.getByRole("button", { name: "Add group" }).click(LOAD);
    const box = page.locator(".k-card", { hasText: "New group" }).getByRole("combobox", { name: "Creature" });
    await box.click();
    await box.fill("creature");
    await expect(page.getByRole("listbox", { name: "Creature" })).toBeVisible(LOAD);
    await shot(page, "50-phone-raids-creature-wolf");
  });

  test("51 Players > Give an item", async ({ page }) => {
    await kilnwarden(page, "players");
    const box = page.getByRole("combobox", { name: "Give an item" });
    await box.click(LOAD);
    await box.fill(Q.sword);
    await expect(page.getByRole("listbox").getByRole("option").first()).toBeVisible(LOAD);
    await shot(page, "51-phone-players-give-item-sword");
  });

  test("52 Content: the entry picker", async ({ page }) => {
    await kilnwarden(page, "content");
    const box = page.getByRole("combobox", { name: "Look up" });
    await box.click(LOAD);
    await box.fill(Q.sword);
    await expect(page.getByRole("listbox").getByRole("option").first()).toBeVisible(LOAD);
    await shot(page, "52-phone-content-entry-picker");
  });

  test("53 Zones: Pick on the map", async ({ page }) => {
    await kilnwarden(page, "zones");
    await page.getByRole("button", { name: "Pick on the map" }).click(LOAD);
    const dialog = page.getByRole("dialog", { name: /Pick a spot on the map/ });
    await expect(dialog.locator(".ka-map.leaflet-container")).toBeVisible(LOAD);
    await page.waitForTimeout(900);
    await shot(page, "53-phone-zones-pick-on-map");
  });
});
