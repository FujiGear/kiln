// Golden screenshots of the admin pickers' key states (owner 2026-11-29: "modern, sleek, animated, and clean"; the
// looks must not drift back): the creature picker open, the item picker open, Content's entry picker and an entry's
// fields, the map pick dialog, the Teams swatches, and Give an item after picking; each at 1440 px and at a 390 px phone.
// The flows are tested in admin-pickers.spec.ts; the owner's review set is drawn by admin-picker-shots.spec.ts.
//
// The goldens hold NO game art: the pages run against the mocks (the committed synthetic fixture: invented items and
// creatures), no host gives item icons here, so every tile is the fallback (a glyph of the launcher's own icon set).
// What moves by itself (the map's canvas and its live rows) is not drawn; the lists and forms compared are still.
// Compared with a little tolerance (another Chromium build draws type a pixel apart). They are Linux renders: on
// another system the spec is skipped. To redraw them after a change that is meant to be seen:
//   KILN_DEV_PORT=<port> bun x playwright test tests/admin-picker-goldens.spec.ts --update-snapshots
import { expect, test, type Locator, type Page } from "@playwright/test";
import { join } from "node:path";
import { kapServer } from "./fixtures/kapServer";
import { installProtect } from "./fixtures/protectMock";
import type { MockWorld } from "../src/admin/mock/world";

test.skip(process.platform !== "linux", "the goldens are Linux renders");

const LOAD = { timeout: 30_000 };
const HARNESS = (hash: string) => `/src/admin/harness/index.html?kap=ws://kap.test/kap#/servers/lab/admin/${hash}`;
const SIZES = [["1440", { width: 1440, height: 900 }], ["390", { width: 390, height: 844 }]] as const;
const LOOK = { maxDiffPixelRatio: 0.02, threshold: 0.2, animations: "disabled", caret: "hide" } as const;

/** A Kilnwarden page: the web harness over a fake KAP socket (no game art: the host gives no item icons). */
async function kilnwarden(page: Page, hash: string, setup: (world: MockWorld) => void = () => undefined) {
  await page.emulateMedia({ reducedMotion: "reduce" });
  await page.addInitScript(() => { (window as unknown as { __kilnHarnessHost: unknown }).__kilnHarnessHost = { kind: "kilnwarden" }; });
  // the mock's players stand still here (they walk a little every second otherwise: their coordinates on the page
  // change, a line wraps differently, and what is under it moves)
  await kapServer(page, (world) => { world.tick = () => undefined; setup(world); });
  await page.goto(HARNESS(hash));
}

/** The picture is compared once the page's own type is there and the pointer is off it. */
async function still(page: Page) {
  await page.evaluate(() => document.fonts.ready);
  await page.mouse.move(0, 0);
}

/** No tile of a golden holds a picture: only the fallback glyphs. */
async function noArt(scope: Page | Locator) {
  await expect(scope.locator("img.ka-icon")).toHaveCount(0);
}

for (const [size, viewport] of SIZES) {
  test.describe(`${size} px`, () => {
    test.use({ viewport });

    test("the creature picker, open", async ({ page }) => {
      await kilnwarden(page, "raids", (world) => { world.run("groups_set", { name: "Wolf pack", lines: [{ what: "Enemy_Test_A_Melee", count: 3, loot: "game" }] }); });
      await page.getByRole("button", { name: "Add group" }).click(LOAD);
      const form = page.locator(".k-card", { hasText: "New group" });
      const box = form.getByRole("combobox", { name: "Creature" });
      await box.click();
      const list = page.getByRole("listbox", { name: "Creature" });
      await expect(list.getByRole("option").first()).toBeVisible(LOAD);
      await box.press("ArrowDown");
      await still(page);
      await noArt(page);
      await expect(list).toHaveScreenshot(`creature-picker-open-${size}.png`, LOOK);
      // picked: the creature's tile and name in the box, its facts under it (the template name only the box's hover
      // title), the line's own fields
      await box.press("Enter");
      await still(page);
      await expect(form).toHaveScreenshot(`creature-picked-form-${size}.png`, LOOK);
    });

    test("the item picker, open, with fallback tiles", async ({ page }) => {
      await kilnwarden(page, "players");
      const box = page.getByRole("combobox", { name: "Give an item" });
      await box.click(LOAD);
      await box.fill("test s");
      const list = page.getByRole("listbox");
      await expect(list.getByRole("option").nth(4)).toBeVisible(LOAD);
      await box.press("ArrowDown");
      await still(page);
      await noArt(page);
      await expect(list).toHaveScreenshot(`item-picker-open-${size}.png`, LOOK);
    });

    test("Give an item, after picking", async ({ page }) => {
      await kilnwarden(page, "players");
      const box = page.getByRole("combobox", { name: "Give an item" });
      await box.click(LOAD);
      await box.fill("sword");
      await page.getByRole("listbox").getByRole("option", { name: /Test Sword T3/ }).click(LOAD);
      await page.getByRole("group", { name: "Amount" }).getByRole("button", { name: "More: Amount" }).click();
      await page.getByRole("radiogroup", { name: "Rarity" }).getByRole("radio", { name: "Epic", exact: true }).click();
      await still(page);
      const give = page.locator(".ka-give");
      await noArt(give);
      await expect(give).toHaveScreenshot(`give-item-picked-${size}.png`, LOOK);
    });

    test("Content: the entry picker, and an entry's fields", async ({ page }) => {
      await kilnwarden(page, "content");
      const box = page.getByRole("combobox", { name: "Look up" });
      await box.click(LOAD);
      await box.fill("sword_t1");
      const list = page.getByRole("listbox");
      await expect(list.getByRole("group", { name: "Recipes" })).toBeVisible(LOAD);
      await still(page);
      await noArt(page);
      await expect(list).toHaveScreenshot(`content-entry-picker-${size}.png`, LOOK);
      // an entry nobody has a display name for: the guess, in its own style
      await box.fill("Drop_Test");
      await expect(list.locator('[role="option"][title*="Drop_Test_Creature_A"]')).toBeVisible(LOAD);
      await still(page);
      await expect(list).toHaveScreenshot(`content-entry-picker-guess-${size}.png`, LOOK);
      // a recipe's card: what it makes as its name and tile, its ingredients as rows, its fields as typed controls
      await box.fill("Recipe_Test_Weapon_Sword_T1");
      await list.locator('[role="option"][title*="Recipe_Test_Weapon_Sword_T1"]').click(LOAD);
      const entry = page.locator(".ka-entry");
      await expect(entry.getByRole("group", { name: "Needs" })).toBeVisible(LOAD);
      await still(page);
      await noArt(entry);
      await expect(entry).toHaveScreenshot(`content-entry-fields-${size}.png`, LOOK);
    });

    test("the map pick dialog", async ({ page }) => {
      await kilnwarden(page, "zones");
      const pick = page.getByRole("button", { name: "Pick on the map" });
      await expect(pick).toBeVisible(LOAD);
      await still(page);
      // the centre's row: the coordinate boxes, the button with its pin, the players to stand at
      await expect(page.locator(".k-field", { has: pick })).toHaveScreenshot(`zones-centre-${size}.png`, LOOK);
      await pick.click();
      const dialog = page.getByRole("dialog", { name: /Pick a spot on the map/ });
      await expect(dialog.locator(".ka-map.leaflet-container")).toBeVisible(LOAD);
      // no map art here: its banner comes once the art's probe has answered (a slow run took the picture before that)
      await expect(dialog.locator(".ka-map-noart")).toBeVisible(LOAD);
      await page.waitForTimeout(600);  // the map's first size
      await still(page);
      // the map's canvas and its live rows move by themselves, so they are not drawn (fixtures/golden-still.css): the
      // dialog's frame and how its parts stand are compared (on a phone: the map above its side panel)
      await expect(dialog).toHaveScreenshot(`map-pick-dialog-${size}.png`, { ...LOOK, stylePath: join(import.meta.dirname, "fixtures", "golden-still.css") });
    });

    test("Teams: the colour swatches", async ({ page }) => {
      await kilnwarden(page, "teams", (world) => installProtect(world));
      await page.getByRole("button", { name: "New team" }).click(LOAD);
      const form = page.locator(".k-card", { hasText: "A player is in one team at most." });
      await expect(form.getByRole("radiogroup", { name: "Colour" })).toBeVisible(LOAD);
      await still(page);
      await expect(form).toHaveScreenshot(`teams-swatches-${size}.png`, LOOK);
    });
  });
}
