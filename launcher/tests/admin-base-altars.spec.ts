// Each Flame Altar of a base (0.2.0-dev.32's next patch, AlphaNovaLight), in a plain page as Kilnwarden hosts the admin
// pages (src/admin/harness with host.kind "kilnwarden", the fake KAP/1 server of fixtures/kapServer.ts over the mock
// Kiln.Admin: the fixture's three altars as two bases): the Bases page's rows open to their altars (name or
// "Flame Altar 2/2", level, position, abandoned, "Show on the map", which opens the map and flashes the pin); without
// altars_list the lines are names only, with a hint; on the map the pins name their base, the Live tab lists the altars
// by base and "Show base" fits the base's box. The Kiln Launcher's map lists the altars as it did.
import { expect, test, type Page } from "@playwright/test";
import { kapServer } from "./fixtures/kapServer";
import { installProtect } from "./fixtures/protectMock";
import type { MockWorld } from "../src/admin/mock/world";

const HARNESS = (hash: string) => `/src/admin/harness/index.html?kap=ws://kap.test/kap#/servers/lab/admin/${hash}`;
const LOAD = { timeout: 30_000 };
const HALL = "6f1c2a90-0000-4000-8000-000000000001";
const CAMP = "6f1c2a90-0000-4000-8000-000000000003";

async function kilnwarden(page: Page, hash: string, setup: (world: MockWorld) => void = () => undefined) {
  await page.addInitScript(() => { (window as unknown as { __kilnHarnessHost: unknown }).__kilnHarnessHost = { kind: "kilnwarden" }; });
  const kap = await kapServer(page, setup);
  await page.goto(HARNESS(hash));
  return kap;
}

test.describe("the Bases page", () => {
  test("a base's row opens to its Flame Altars: name or Flame Altar n/m, level, position, abandoned", async ({ page }) => {
    await kilnwarden(page, "bases", (w) => installProtect(w));
    const hall = page.getByRole("row", { name: /Brannoc's hall/ });
    await expect(hall).toBeVisible(LOAD);
    // every row is in the page: no aria-rowcount (it said 2 for a head row and two bases)
    await expect(page.getByRole("table", { name: "Bases" })).not.toHaveAttribute("aria-rowcount", /.*/);
    const expand = page.getByTestId(`base-expand-${HALL}`), altars = page.getByTestId(`base-altars-${HALL}`);
    await expect(expand).toHaveText("2 altars");
    await expect(expand).toHaveAttribute("aria-expanded", "false");
    await expect(altars).toBeHidden();
    await expand.click();
    await expect(expand).toHaveAttribute("aria-expanded", "true");
    await expect(altars).toBeVisible();
    const lines = altars.locator(".ka-base-altar");
    await expect(lines).toHaveCount(2);
    await expect(lines.nth(0)).toContainText("Brannoc's hall");
    await expect(lines.nth(0).locator(".ka-level")).toHaveText("Level 3");
    await expect(lines.nth(0)).toContainText("X 4200 · Z 1800 · H 60");
    await expect(lines.nth(1)).toContainText("Flame Altar 2/2");
    await expect(lines.nth(1).locator(".ka-level")).toHaveText("Level 2");
    await expect(lines.nth(1)).toContainText("X 4700 · Z 1800 · H 62");
    await expect(altars).not.toContainText("Abandoned");
    await expect(page.getByTestId("base-altars-hint")).toHaveCount(0);
    // the row is still the base's row: its owner, its protection, Edit
    await expect(hall).toContainText("team Tidewardens");
    await expect(hall.getByRole("button", { name: "Edit" })).toBeVisible();
    // the other base: one altar, abandoned; each base opens by itself
    const camp = page.getByTestId(`base-altars-${CAMP}`);
    await expect(page.getByTestId(`base-expand-${CAMP}`)).toHaveText("1 altar");
    await expect(camp).toBeHidden();
    await page.getByTestId(`base-expand-${CAMP}`).click();
    await expect(camp.locator(".ka-base-altar")).toHaveCount(1);
    await expect(camp).toContainText("Old camp");
    await expect(camp).toContainText("Level 1");
    await expect(camp).toContainText("Abandoned");
    // and shuts again
    await expand.click();
    await expect(altars).toBeHidden();
    await expect(camp).toBeVisible();
  });

  test("Show on the map opens the map on the altar and flashes its pin", async ({ page }) => {
    await kilnwarden(page, "bases");
    await page.getByTestId(`base-expand-${HALL}`).click(LOAD);
    await page.getByTestId("base-altar-5102-show").click();
    await expect(page).toHaveURL(/#\/servers\/lab\/admin\/map$/);
    await expect(page.locator(".ka-map.leaflet-container")).toBeVisible(LOAD);
    const pin = page.locator(".ka-altar.flash");
    await expect(pin).toHaveCount(1, LOAD);
    await expect(pin).toContainText("Brannoc's hall · altar 2 of 2");
    // the pin is in view, near the middle of the map
    const map = (await page.locator(".ka-map").boundingBox())!, at = (await pin.boundingBox())!;
    expect(Math.abs(at.x + at.width / 2 - (map.x + map.width / 2))).toBeLessThan(40);
    expect(Math.abs(at.y + at.height / 2 - (map.y + map.height / 2))).toBeLessThan(40);
  });

  test("Show on the map where the map's Flame Altars were switched off: they come back on, and the pin flashes", async ({ page }) => {
    // the map remembers its layers (kiln.admin.map.v1): this browser had the Flame Altars hidden
    await page.addInitScript(() => localStorage.setItem("kiln.admin.map.v1", JSON.stringify({ altars: false })));
    await kilnwarden(page, "bases");
    await page.getByTestId(`base-expand-${HALL}`).click(LOAD);
    await page.getByTestId("base-altar-5102-show").click();
    await expect(page).toHaveURL(/#\/servers\/lab\/admin\/map$/);
    await expect(page.getByRole("checkbox", { name: "Show Flame Altars and their build zones" })).toBeChecked(LOAD);
    await expect(page.locator(".ka-altar.flash")).toHaveCount(1, LOAD);
    await expect(page.locator(".ka-altar.flash")).toContainText("Brannoc's hall · altar 2 of 2");
  });

  test("a role that may not read the Flame Altars list: the altars by name only, and a hint", async ({ page }) => {
    // the server's Kiln has altars_list, the session doesn't list it (the host opens it to moderators and up): the mock's
    // bases_list then has each altar's entity and id only, as Kiln.Admin without kiln.build
    const kap = await kilnwarden(page, "bases", (w) => { w.ops = w.ops.filter((o) => o !== "altars_list"); w.kiln = "0.2.0-dev.31.32"; });
    await page.getByTestId(`base-expand-${HALL}`).click(LOAD);
    const altars = page.getByTestId(`base-altars-${HALL}`);
    await expect(altars.locator(".ka-base-altar")).toHaveText(["Flame Altar 1/2", "Flame Altar 2/2"]);
    await expect(altars.locator(".ka-level")).toHaveCount(0);
    await expect(altars.getByRole("button", { name: "Show on the map" })).toHaveCount(0);
    await expect(page.getByTestId("base-altars-hint").first()).toHaveText("Positions and levels come with the Flame Altars list: it needs Kiln 0.2.0-dev.31.32 or later on the server and a role that may read it.");
    expect(kap.frames.some((f) => f.t === "req" && f.op === "altars_list")).toBe(false);
  });

  test("without the list, what bases_list itself says of each altar is shown (pos, level, name)", async ({ page }) => {
    await kilnwarden(page, "bases", (w) => {
      const bases = w.run("bases_list", {});
      w.ops = w.ops.filter((o) => o !== "altars_list");
      (w as unknown as { op_bases_list: () => unknown }).op_bases_list = () => bases;
    });
    await page.getByTestId(`base-expand-${HALL}`).click(LOAD);
    const lines = page.getByTestId(`base-altars-${HALL}`).locator(".ka-base-altar");
    await expect(lines.nth(0)).toContainText("Brannoc's hall");
    await expect(lines.nth(0)).toContainText("Level 3");
    await expect(lines.nth(1)).toContainText("X 4700 · Z 1800 · H 62");
    await expect(lines.nth(1).getByRole("button", { name: "Show on the map" })).toBeVisible();
    await expect(page.getByTestId("base-altars-hint")).toHaveCount(0);
  });
});

test.describe("the map", () => {
  test("Kilnwarden: the pins name their base, the Live tab lists the altars by base, Show base fits the base's box", async ({ page }) => {
    await kilnwarden(page, "map");
    await expect(page.locator(".ka-map.leaflet-container")).toBeVisible(LOAD);
    await expect(page.locator(".ka-altar")).toHaveCount(3, LOAD);
    await expect(page.locator(".ka-altar", { hasText: "Brannoc's hall · altar 1 of 2" })).toHaveCount(1, LOAD);
    await expect(page.locator(".ka-altar", { hasText: "Brannoc's hall · altar 2 of 2" })).toHaveCount(1);
    await expect(page.locator(".ka-altar.off", { hasText: "Old camp" })).toHaveCount(1);
    const hall = page.getByTestId(`map-base-${HALL}`), camp = page.getByTestId(`map-base-${CAMP}`);
    await expect(hall.locator(".ka-map-basehead")).toContainText("Brannoc's hall");
    await expect(hall.locator(".ka-map-basehead")).toContainText("2 altars");
    // under its base's name a row says only which altar it is
    await expect(hall.locator(".ka-map-lrow b")).toHaveText(["Flame Altar 1/2", "Flame Altar 2/2"]);
    await expect(camp.locator(".ka-map-basehead")).toContainText("1 altar");
    await expect(camp.locator(".ka-map-lrow")).toHaveCount(1);
    // Show base: the base fills the view (its two altars, 500 m apart, stand far from each other) and both are in it
    const map = (await page.locator(".ka-map").boundingBox())!;
    const pin = async (name: string) => (await page.locator(".ka-altar", { hasText: name }).boundingBox())!;
    const apart = async () => (await pin("altar 2 of 2")).x - (await pin("altar 1 of 2")).x;
    expect(await apart(), "at the whole world's zoom they are close").toBeLessThan(map.width * 0.1);
    await hall.getByRole("button", { name: "Show base" }).click();
    await expect.poll(apart).toBeGreaterThan(map.width * 0.3);
    for (const name of ["altar 1 of 2", "altar 2 of 2"]) {
      const at = await pin(name);
      expect(at.x).toBeGreaterThan(map.x);
      expect(at.x + at.width).toBeLessThan(map.x + map.width);
      expect(at.y).toBeGreaterThan(map.y);
      expect(at.y + at.height).toBeLessThan(map.y + map.height);
    }
  });

  test("the Kiln Launcher: one list of altars, pins as they were", async ({ page }) => {
    await page.goto("/#/servers/lab/admin/map");
    const section = page.getByTestId("map-altars");
    await expect(section).toContainText("3 Flame Altars", LOAD);
    await expect(section.locator(".ka-map-lrow")).toHaveCount(3);
    await expect(section.locator(".ka-map-base")).toHaveCount(0);
    await expect(section.getByRole("button", { name: "Show base" })).toHaveCount(0);
    await expect(page.locator(".ka-altar span").nth(0)).toHaveText("Brannoc's hall");
    await expect(page.locator(".ka-altar span").nth(1)).toHaveText("Flame Altar");
    await expect(page.locator(".ka-altar", { hasText: "altar 2 of 2" })).toHaveCount(0);
  });
});
