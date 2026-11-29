// The admin map's Flame Altars and its map-made zones (0.2.0-dev.31.32, AlphaNovaLight), in a plain page as Kilnwarden
// hosts the pages (src/admin/harness, the fake KAP/1 server of fixtures/kapServer.ts, the synthetic fixture's
// altars_list): the altar layer with its legend, tooltips and toggle; the one line where the server's Kiln has no
// altars_list; a spot's menu with "Teleport me here" first when the host says who the user is; "New zone here…" with
// its radius handle dragged on the map and the zone saved through zones_add.
import { expect, test, type Page } from "@playwright/test";
import { kapServer } from "./fixtures/kapServer";

const MAP = "/src/admin/harness/index.html?kap=ws://kap.test/kap#/servers/lab/admin/map";
const LOAD = { timeout: 30_000 };
// the fixture's altars stand apart from its players and zones, so nothing covers their markers at the whole world's zoom
// Brannoc, the fixture's first player (an admin)
const SELF = "76561198000000101";

async function selfHost(page: Page) {
  await page.addInitScript((sid) => {
    (window as unknown as { __kilnHarnessHost: unknown }).__kilnHarnessHost = { useSelfSteamId: () => sid };
  }, SELF);
}

async function openMap(page: Page) {
  await page.goto(MAP);
  await expect(page.locator(".ka-map.leaflet-container")).toBeVisible(LOAD);
}

test("the altar layer: markers, their zones' tooltip, the Live tab's legend and count, and its switch", async ({ page }) => {
  await kapServer(page);
  await openMap(page);
  const section = page.getByTestId("map-altars");
  await expect(section).toContainText("3 Flame Altars · Flame level 4 allows 6", LOAD);
  await expect(section).toContainText("Build zone");
  await expect(section).toContainText("Brannoc's hall");
  await expect(page.locator(".ka-altar")).toHaveCount(3);
  await expect(page.locator(".ka-altar.off")).toHaveCount(1);
  await page.locator(".ka-altar", { hasText: "Brannoc's hall" }).hover();
  await expect(page.locator(".ka-tip", { hasText: "Level 3 · 120 × 120 m build zone" })).toBeVisible();
  await expect(page.locator(".ka-tip", { hasText: "One base with 2 altars" })).toBeVisible();
  await section.getByLabel("Show Flame Altars and their build zones").uncheck();
  await expect(page.locator(".ka-altar")).toHaveCount(0);
  await section.getByLabel("Show Flame Altars and their build zones").check();
  await expect(page.locator(".ka-altar")).toHaveCount(3);
});

test("on a Kiln without altars_list, the layer says so in one line and the rest of the map works", async ({ page }) => {
  await kapServer(page, (w) => { w.ops = w.ops.filter((o) => o !== "altars_list"); w.kiln = "0.2.0-dev.31.31"; });
  await openMap(page);
  await expect(page.getByTestId("map-altars-note")).toHaveText("Flame Altars need Kiln 0.2.0-dev.31.32 or later on the server (it runs 0.2.0-dev.31.31).", LOAD);
  await expect(page.locator(".ka-altar")).toHaveCount(0);
  await expect(page.locator(".ka-player").first()).toBeVisible(LOAD);
});

test("a role the host doesn't open altars_list to (a Kilnwarden viewer): no Flame Altars section, no markers, no request", async ({ page }) => {
  // the server's Kiln has the op; the host's ready lists only what this user's role may use (Kilnwarden 0.1.8: moderators)
  const kap = await kapServer(page, (w) => { w.ops = w.ops.filter((o) => o !== "altars_list"); w.kiln = "0.2.0-dev.31.32"; });
  await openMap(page);
  await expect(page.locator(".ka-player").first()).toBeVisible(LOAD);
  // the Live tab's other sections are there (the zones'), the altars' is not
  await expect(page.locator(".ka-map-group").first()).toBeVisible();
  await expect(page.getByTestId("map-altars")).toHaveCount(0);
  await expect(page.getByTestId("map-altars-note")).toHaveCount(0);
  await expect(page.locator(".ka-altar")).toHaveCount(0);
  // and nothing asks for them (no refused request every 15 s)
  expect(kap.frames.some((f) => f.t === "req" && f.op === "altars_list")).toBe(false);
});

test("a spot's menu: Teleport me here first, then each other player; an altar's: teleport there and a new zone", async ({ page }) => {
  await selfHost(page);
  await kapServer(page);
  await openMap(page);
  await expect(page.locator(".ka-player").first()).toBeVisible(LOAD);
  const box = (await page.locator(".ka-map").boundingBox())!;
  // the world's middle: no player, zone or altar of the fixture near it
  await page.mouse.click(box.x + box.width * 0.5, box.y + box.height * 0.5, { button: "right" });
  const menu = page.locator(".ka-map-menu");
  await expect(menu).toBeVisible();
  const items = await menu.getByRole("menuitem").allTextContents();
  const tp = items.filter((t) => t.startsWith("Teleport"));
  expect(tp[0]).toBe("Teleport me here");
  expect(tp).not.toContain("Teleport Brannoc here");
  expect(tp.length).toBeGreaterThan(1);
  expect(items).toContain("New zone here…");
  await page.locator(".ka-altar", { hasText: "Brannoc's hall" }).click({ button: "right" });
  await expect(menu.locator(".ka-map-mh")).toContainText("Brannoc's hall");
  await expect(menu.getByRole("menuitem", { name: "Teleport me to Brannoc's hall" })).toBeVisible();
  await menu.getByRole("menuitem", { name: "New zone here…" }).click();
  await expect(menu.getByPlaceholder("Zone name")).toHaveValue("Brannoc's hall");
  await expect(page.locator(".ka-zone-handle")).toBeVisible();
  // another menu: the zone drawn for this one goes
  await page.mouse.click(box.x + box.width * 0.5, box.y + box.height * 0.5, { button: "right" });
  await expect(menu.locator(".ka-map-mh")).toContainText("This spot");
  await expect(page.locator(".ka-zone-handle")).toHaveCount(0);
});

test("New zone here: the centre is the clicked spot, the radius handle sizes it, zones_add saves it", async ({ page }) => {
  const kap = await kapServer(page);
  await openMap(page);
  await expect(page.locator(".ka-player").first()).toBeVisible(LOAD);
  const box = (await page.locator(".ka-map").boundingBox())!;
  const at = { x: box.x + box.width * 0.6, y: box.y + box.height * 0.5 };
  await page.mouse.click(at.x, at.y, { button: "right" });
  const menu = page.locator(".ka-map-menu");
  await menu.getByRole("menuitem", { name: "New zone here…" }).click();
  const radius = menu.locator("input[inputmode=numeric]");
  await expect(radius).toHaveValue("30");
  const handle = page.locator(".ka-zone-handle");
  await expect(handle).toBeVisible();
  const h = (await handle.boundingBox())!;
  await page.mouse.move(h.x + h.width / 2, h.y + h.height / 2);
  await page.mouse.down();
  await page.mouse.move(h.x + h.width / 2 - 40, h.y + h.height / 2, { steps: 4 });
  await page.mouse.move(h.x + h.width / 2 - 80, h.y + h.height / 2, { steps: 4 });
  await page.mouse.up();
  await expect(menu).toBeVisible();  // the drag never closed the form
  const dragged = Number(await radius.inputValue());
  expect(dragged).toBeGreaterThan(30);
  // typing moves the circle's handle back in step
  await radius.fill("45");
  await menu.getByPlaceholder("Zone name").fill("Map zone");
  await menu.getByRole("button", { name: "Add zone" }).click();
  await expect.poll(() => kap.frames.find((f) => f.t === "req" && f.op === "zones_add")?.args as Record<string, unknown> | undefined).toMatchObject({ name: "Map zone", radius: 45 });
  const args = kap.frames.find((f) => f.t === "req" && f.op === "zones_add")!.args as { x: number; z: number };
  expect(Number.isFinite(args.x) && Number.isFinite(args.z)).toBe(true);
  await expect(page.locator(".ka-zone span", { hasText: "Map zone" })).toBeVisible();
});
