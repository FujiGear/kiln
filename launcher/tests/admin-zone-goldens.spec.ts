// Golden screenshots of Kilnwarden's zone presets and of a base's Flame Altars (0.2.0-dev.32.1,
// AlphaNovaLight; owner: "modern, sleek, animated, clean", visual pickers, display names), each at 1440 px and at a
// 390 px phone: the Zones page's "Add a zone" with the safe tile picked (a new safe zone: healing off, enemies kept off;
// 0.2.0-dev.32.2), a safe zone that heals opened to change it, and the zones' badges, the map's zone form with the PvP
// tile picked and its PvP-mode note, the Bases page's rows opened to their altars, and the Live tab's altars
// by base. Since 0.2.0-dev.32.3 the zone forms lead with the Sphere / Box tiles and the table's last column is each zone's
// shape and size. The flows are tested in admin-zone-presets.spec.ts, admin-zone-shapes.spec.ts and admin-base-altars.spec.ts.
//
// As admin-picker-goldens.spec.ts: NO game art (the mocks' invented content; the map has no art here and is not drawn),
// still pictures (reduced motion, the mock's players stand still), a little tolerance, Linux renders only. To redraw
// them after a change that is meant to be seen (`all`: a picture whose change is within the tolerance is redrawn too):
//   KILN_DEV_PORT=<port> bun x playwright test tests/admin-zone-goldens.spec.ts --update-snapshots=all
import { expect, test, type Page } from "@playwright/test";
import { join } from "node:path";
import { kapServer } from "./fixtures/kapServer";
import { installProtect } from "./fixtures/protectMock";
import type { MockWorld } from "../src/admin/mock/world";

test.skip(process.platform !== "linux", "the goldens are Linux renders");

const LOAD = { timeout: 30_000 };
const HARNESS = (hash: string) => `/src/admin/harness/index.html?kap=ws://kap.test/kap#/servers/lab/admin/${hash}`;
const SIZES = [["1440", { width: 1440, height: 900 }], ["390", { width: 390, height: 844 }]] as const;
const LOOK = { maxDiffPixelRatio: 0.02, threshold: 0.2, animations: "disabled", caret: "hide" } as const;
const STILL = join(import.meta.dirname, "fixtures", "golden-still.css");
const HALL = "6f1c2a90-0000-4000-8000-000000000001";
const CAMP = "6f1c2a90-0000-4000-8000-000000000003";

/** Kilnwarden's host with the zones' kinds switched on, as its web entry does; no host art. */
async function kilnwarden(page: Page, hash: string, setup: (world: MockWorld) => void = () => undefined) {
  await page.emulateMedia({ reducedMotion: "reduce" });
  await page.addInitScript(() => {
    const w = window as unknown as Record<string, unknown>;
    w.__kilnHarnessHost = { kind: "kilnwarden" };
    w.__kilnHarnessProtect = true;
  });
  await kapServer(page, (world) => { world.tick = () => undefined; setup(world); });
  await page.goto(HARNESS(hash));
}

async function still(page: Page) {
  await page.evaluate(() => document.fonts.ready);
  await page.mouse.move(0, 0);
  // no golden holds a picture of the game: these screens have no icon tiles at all
  await expect(page.locator("img.ka-icon")).toHaveCount(0);
}

/** A PvP zone and a safe zone that heals and is calm, beside the fixture's two protection zones. */
function kindsOfZones(w: MockWorld) {
  w.run("zones_add", { name: "Duel ring", x: 3000, y: 50, z: 2000, radius: 40, deny: [], pvp: "arena" });
  w.run("zones_add", { name: "Haven", x: 3600, y: 50, z: 3600, radius: 60, deny: [], pvp: "safe", heal: 4, calm: true });
}

for (const [size, viewport] of SIZES) {
  test.describe(`${size} px`, () => {
    test.use({ viewport });

    test("the Zones page: Add a zone with the safe tile picked; the zones' kinds in the table", async ({ page }) => {
      await kilnwarden(page, "zones", kindsOfZones);
      const form = page.locator("form", { has: page.getByText("Add a zone", { exact: true }) });
      await expect(form.getByTestId("zone-kind-pvp")).toBeVisible(LOAD);
      await still(page);
      // nothing picked: the three tiles
      await expect(form).toHaveScreenshot(`zones-kinds-${size}.png`, LOOK);
      await form.getByTestId("zone-kind-safe").click();
      await expect(form.getByTestId("zone-safe-calm")).toBeVisible();
      await form.locator("#zone-name").fill("Haven two");
      await form.locator("#zone-name").blur();
      await still(page);
      await expect(form).toHaveScreenshot(`zones-safe-picked-${size}.png`, LOOK);
      // a zone that heals, opened to change it: its heal switch on at its own rate, the tile saying it heals
      await page.getByRole("table", { name: "Zones" }).getByRole("row", { name: /Haven/ }).click();
      const change = page.locator("form", { has: page.getByText("Change Haven", { exact: true }) });
      await expect(change.getByTestId("zone-safe-heal").getByRole("switch")).toBeChecked();
      await change.locator("#zone-name").blur();
      await still(page);
      await expect(change).toHaveScreenshot(`zones-safe-heals-change-${size}.png`, LOOK);
      await change.getByRole("button", { name: "Cancel" }).click();
      const table = page.getByRole("table", { name: "Zones" });
      await expect(table.getByRole("row", { name: /Haven/ })).toContainText("Calm");
      // the rows alone (the table fills the page: mostly empty, and a small change would pass the tolerance)
      await expect(table.locator(".k-table-scroll > div")).toHaveScreenshot(`zones-table-kinds-${size}.png`, LOOK);
    });

    test("the map's zone form: the PvP tile picked, with its note on the server's PvP mode", async ({ page }) => {
      await kilnwarden(page, "map");
      await expect(page.locator(".ka-map.leaflet-container")).toBeVisible(LOAD);
      await expect(page.locator(".ka-player").first()).toBeVisible(LOAD);
      // a phone: the side panel is put away, the map has the window
      if (size === "390") await page.locator(".ka-map-sidetoggle").click();
      await page.waitForTimeout(600);  // the map's size
      const box = (await page.locator(".ka-map").boundingBox())!;
      await page.mouse.click(box.x + box.width * 0.6, box.y + box.height * 0.3, { button: "right" });
      const menu = page.locator(".ka-map-menu");
      await menu.getByRole("menuitem", { name: "New zone here…" }).click();
      await menu.getByPlaceholder("Zone name").fill("Duel ring");
      await page.getByTestId("zone-kind-pvp").click();
      await expect(page.getByTestId("zone-pvp-mode-note")).toBeVisible();
      await menu.getByPlaceholder("Zone name").blur();
      await still(page);
      // the map itself is not drawn (no art, and its live overlays move): the form over it is
      await expect(menu).toHaveScreenshot(`map-zone-form-pvp-${size}.png`, { ...LOOK, stylePath: STILL });
      // a safe zone: the two switches on its tile
      await page.getByTestId("zone-kind-safe").click();
      await expect(page.getByTestId("zone-safe-heal")).toBeVisible();
      await still(page);
      await expect(menu).toHaveScreenshot(`map-zone-form-safe-${size}.png`, { ...LOOK, stylePath: STILL });
    });

    test("the Bases page: two bases opened to their Flame Altars", async ({ page }) => {
      await kilnwarden(page, "bases", (world) => installProtect(world));
      const list = page.locator(".k-card", { has: page.getByRole("table", { name: "Bases" }) });
      await expect(list.getByRole("row", { name: /Brannoc's hall/ })).toBeVisible(LOAD);
      await still(page);
      await expect(list).toHaveScreenshot(`bases-closed-${size}.png`, LOOK);
      await page.getByTestId(`base-expand-${HALL}`).click();
      await page.getByTestId(`base-expand-${CAMP}`).click();
      await expect(page.getByTestId(`base-altars-${CAMP}`)).toContainText("Abandoned");
      await still(page);
      await expect(list).toHaveScreenshot(`bases-altars-open-${size}.png`, LOOK);
    });

    test("the map's Live tab: the Flame Altars by base", async ({ page }) => {
      await kilnwarden(page, "map");
      await expect(page.locator(".ka-map.leaflet-container")).toBeVisible(LOAD);
      const section = page.getByTestId("map-altars");
      await expect(section.getByTestId(`map-base-${CAMP}`)).toBeVisible(LOAD);
      await section.scrollIntoViewIfNeeded();
      await still(page);
      await expect(section).toHaveScreenshot(`map-altars-by-base-${size}.png`, LOOK);
    });
  });
}
