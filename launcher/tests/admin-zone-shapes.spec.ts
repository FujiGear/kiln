// Box zones (0.2.0-dev.32.3, AlphaNovaLight; Kiln.Admin's zone shapes), in a plain page as Kilnwarden hosts the admin
// pages (src/admin/harness with host.kind "kilnwarden" and the protect features on, fixtures/kapServer.ts over the mock
// Kiln.Admin, which keeps the contract's shape, size and zoneShapes): the Zones page's Sphere / Box tiles and the box
// editor (the plan's handles, the chips, the height), what it sends; the map's "New zone here…" as a box with a handle
// on each side and corner; "Change the size…" on a box; boxes drawn as boxes; the Box tile off on an older server; and
// the Kiln Launcher keeping a box a box (no radius to change, its size said).
import { expect, test, type Page } from "@playwright/test";
import { kapServer, type Frame } from "./fixtures/kapServer";
import type { MockWorld } from "../src/admin/mock/world";

const HARNESS = (hash: string) => `/src/admin/harness/index.html?kap=ws://kap.test/kap#/servers/lab/admin/${hash}`;
const LOAD = { timeout: 30_000 };

async function kilnwarden(page: Page, hash: string, setup: (world: MockWorld) => void = () => undefined) {
  await page.addInitScript(() => {
    const w = window as unknown as Record<string, unknown>;
    w.__kilnHarnessHost = { kind: "kilnwarden" };
    w.__kilnHarnessProtect = true;
  });
  const kap = await kapServer(page, setup);
  await page.goto(HARNESS(hash));
  return kap;
}
const sent = (frames: Frame[], op: string) => frames.filter((f) => f.t === "req" && f.op === op).map((f) => f.args as Record<string, unknown>);
const wall = (w: MockWorld) => { w.run("zones_add", { name: "Long wall", x: 3000, y: 50, z: 2000, shape: "box", size: { x: 120, y: 30, z: 20 }, deny: ["build"] }); };

async function newZoneHere(page: Page, fx = 0.6, fy = 0.4) {
  await expect(page.locator(".ka-map.leaflet-container")).toBeVisible(LOAD);
  await expect(page.locator(".ka-player").first()).toBeVisible(LOAD);
  const box = (await page.locator(".ka-map").boundingBox())!;
  await page.mouse.click(box.x + box.width * fx, box.y + box.height * fy, { button: "right" });
  const menu = page.locator(".ka-map-menu");
  await menu.getByRole("menuitem", { name: "New zone here…" }).click();
  await expect(menu.getByPlaceholder("Zone name")).toBeVisible();
  return menu;
}

/** Drags an element by (dx, dy) pixels with the mouse, in steps. */
async function dragBy(page: Page, selector: ReturnType<Page["locator"]>, dx: number, dy: number, mods: ("Shift" | "Alt")[] = []) {
  const b = (await selector.boundingBox())!;
  const x = b.x + b.width / 2, y = b.y + b.height / 2;
  for (const m of mods) await page.keyboard.down(m);
  await page.mouse.move(x, y);
  await page.mouse.down();
  for (let i = 1; i <= 8; i++) await page.mouse.move(x + (dx * i) / 8, y + (dy * i) / 8);
  await page.mouse.up();
  for (const m of mods) await page.keyboard.up(m);
}

test.describe("the Zones page", () => {
  test("a PvP zone as a box: the tiles, the plan's handles, the chips and the height, sent as shape and size", async ({ page }) => {
    const kap = await kilnwarden(page, "zones");
    const form = page.locator("form", { has: page.getByText("Add a zone", { exact: true }) });
    await form.getByTestId("zone-kind-pvp").click(LOAD);
    const shapes = form.getByRole("radiogroup", { name: "Shape" });
    await expect(shapes.getByRole("radio")).toHaveCount(2);
    await expect(form.getByTestId("zone-shape-sphere")).toHaveAttribute("aria-checked", "true");
    await expect(form.getByRole("slider", { name: "Radius in metres, 1 to 2000" })).toBeVisible();
    await form.getByTestId("zone-shape-box").click();
    // the box around the sphere: 60 m each way from the 30 m radius; no radius any more
    await expect(form.getByRole("slider", { name: "Radius in metres, 1 to 2000" })).toHaveCount(0);
    await expect(form.getByTestId("zone-size-readout")).toContainText("60 × 60 m, 60 m high");
    await expect(form.getByTestId("zone-size-readout")).toContainText("3,600 m² of ground");
    // never a text box for a size: chips that scroll, drag and take the arrows
    await expect(form.getByRole("spinbutton", { name: "East–west" })).toHaveAttribute("aria-valuenow", "60");
    await form.getByRole("spinbutton", { name: "East–west" }).hover();
    await page.mouse.wheel(0, -100);
    await expect(form.getByRole("spinbutton", { name: "East–west" })).toHaveAttribute("aria-valuenow", "61");
    await form.getByRole("spinbutton", { name: "North–south" }).focus();
    await page.keyboard.press("Shift+ArrowDown");
    await expect(form.getByRole("spinbutton", { name: "North–south" })).toHaveAttribute("aria-valuenow", "50");
    await dragBy(page, form.getByRole("spinbutton", { name: "North–south" }), 40, 0);
    await expect(form.getByRole("spinbutton", { name: "North–south" })).toHaveAttribute("aria-valuenow", "60");
    // the plan seen from above: the east side dragged out grows the box east-west, the centre follows it
    for (const [k, v] of [["x", "3600"], ["y", "50"], ["z", "3600"]]) await form.getByRole("textbox", { name: k, exact: true }).fill(v);
    await dragBy(page, form.locator('[data-grip="e"]'), 30, 0);
    const ew = Number(await form.getByRole("spinbutton", { name: "East–west" }).getAttribute("aria-valuenow"));
    expect(ew).toBeGreaterThan(61);
    await expect(form.getByRole("textbox", { name: "x", exact: true })).toHaveValue(String(3600 + (ew - 61) / 2));
    // the height: a preset, then the slider
    await form.getByTestId("zone-height-sky").click();
    await expect(form.getByRole("spinbutton", { name: "Height" })).toHaveAttribute("aria-valuenow", "4000");
    await form.getByTestId("zone-height-house").click();
    await expect(form.getByTestId("zone-height-house")).toHaveAttribute("aria-pressed", "true");
    // switching back to a sphere keeps its radius; to a box again, its sides
    await form.getByTestId("zone-shape-sphere").click();
    await expect(form.getByRole("slider", { name: "Radius in metres, 1 to 2000" })).toBeVisible();
    await form.getByTestId("zone-shape-box").click();
    await expect(form.getByRole("spinbutton", { name: "East–west" })).toHaveAttribute("aria-valuenow", String(ew));
    await form.locator("#zone-name").fill("Arena hall");
    await form.getByRole("button", { name: "Add zone" }).click();
    await expect(page.getByText("Added Arena hall")).toBeVisible();
    const args = sent(kap.frames, "zones_add")[0];
    expect(args).toMatchObject({ name: "Arena hall", shape: "box", size: { x: ew, y: 30, z: 60 }, pvp: "arena", deny: [] });
    expect("radius" in args).toBe(false);
    // the table: a box icon and its sides
    const row = page.getByRole("row", { name: /Arena hall/ });
    await expect(row.locator('.ka-zone-size[data-shape="box"]')).toContainText(`${ew} × 60 × 30 m`);
  });

  test("a box opened to change: its sides, a size change sends size only beside the rest; Shape it on the map opens its handles", async ({ page }) => {
    const kap = await kilnwarden(page, "zones", wall);
    const row = page.getByRole("row", { name: /Long wall/ });
    await expect(row.locator('.ka-zone-size[data-shape="box"]')).toContainText("120 × 20 × 30 m", LOAD);
    await row.click();
    const form = page.locator("form", { has: page.getByText("Change Long wall", { exact: true }) });
    await expect(form.getByTestId("zone-shape-box")).toHaveAttribute("aria-checked", "true");
    await expect(form.getByTestId("zone-size-readout")).toContainText("120 × 20 m, 30 m high");
    await form.getByRole("spinbutton", { name: "Height" }).focus();
    await page.keyboard.press("Shift+ArrowUp");
    await form.getByRole("button", { name: "Save zone" }).click();
    await page.getByRole("dialog").getByRole("button", { name: "Add anyway" }).click();  // (it refuses building and has no owners)
    await expect(page.getByText("Saved Long wall")).toBeVisible();
    const args = sent(kap.frames, "zones_add").at(-1)!;
    expect(args).toMatchObject({ name: "Long wall", shape: "box", size: { x: 120, y: 40, z: 20 } });
    expect("radius" in args).toBe(false);
    await expect(row.locator(".ka-zone-size")).toContainText("120 × 20 × 40 m");

    await row.click();
    await form.getByTestId("zone-shape-on-map").click();
    const menu = page.locator(".ka-map-menu");
    await expect(menu).toContainText("Size of Long wall", LOAD);
    await expect(page.locator(".ka-box-grip")).toHaveCount(9);
    await expect(menu.getByTestId("zone-size-readout")).toContainText("120 × 20 m, 40 m high");
  });

  test("a thin wall in the plan: its corners hide, its side handles stay apart, and a side moves by as much as the pointer", async ({ page }) => {
    await kilnwarden(page, "zones", (w) => { w.run("zones_add", { name: "Thin wall", x: 100, y: 10, z: 100, shape: "box", size: { x: 100, y: 10, z: 2 }, deny: ["build"] }); });
    await page.getByRole("row", { name: /Thin wall/ }).click(LOAD);
    const plan = page.getByTestId("zone-plan");
    // 2 m north-south is ~3 px in the plan: the corners hide and the north and south handles keep apart
    await expect(plan.locator(".ka-zplan-grip.corner")).toHaveCount(0);
    await expect(plan.locator(".ka-zplan-grip.side")).toHaveCount(4);
    const n = (await plan.locator('[data-grip="n"]').boundingBox())!, s = (await plan.locator('[data-grip="s"]').boundingBox())!;
    expect(s.y - n.y).toBeGreaterThanOrEqual(22);
    // the north handle (held clear of the edge) dragged 20 px north: the side moves by 20 px' worth, never jumps to the
    // pointer (the plan's scale: the box fills 62% of its 280 x 176 frame)
    const r = (await plan.locator("svg").boundingBox())!;
    const metresPerPx = 280 / r.width / Math.min((280 * 0.62) / 100, (176 * 0.62) / 2);
    await dragBy(page, plan.locator('[data-grip="n"]'), 0, -20);
    const ns = Number(await page.getByRole("spinbutton", { name: "North–south" }).getAttribute("aria-valuenow"));
    expect(Math.abs(ns - (2 + 20 * metresPerPx))).toBeLessThanOrEqual(1.5);
  });

  test("an older server (no zoneShapes): the Box tile is off and says which Kiln it needs", async ({ page }) => {
    await kilnwarden(page, "zones", (w) => { w.zoneShapes = null; });
    const form = page.locator("form", { has: page.getByText("Add a zone", { exact: true }) });
    await form.getByTestId("zone-kind-pvp").click(LOAD);
    await expect(form.getByTestId("zone-shape-box")).toBeDisabled();
    await expect(form.getByTestId("zone-shape-box")).toContainText("Box zones need Kiln 0.2.0-dev.32.3 on the server.");
    await expect(page.getByText("Zones are spheres and take effect at once.")).toBeVisible();
  });
});

test.describe("the map", () => {
  test("New zone here as a box: a handle on each side and corner and one to move it; the drag and the chips agree; added as a box and drawn as one", async ({ page }) => {
    const kap = await kilnwarden(page, "map");
    const menu = await newZoneHere(page);
    await menu.getByTestId("zone-shape-box").click();
    await expect(page.locator(".ka-box-grip")).toHaveCount(9);
    await expect(page.locator(".ka-zone-handle:not(.ka-box-grip)")).toHaveCount(0);
    // zoomed out, the 60 m box is a few pixels wide: its corners hide and its sides' handles stay apart
    await expect(page.locator(".ka-box-grip.corner:visible")).toHaveCount(0);
    await expect(page.locator(".ka-box-grip.side:visible")).toHaveCount(4);
    const ew = menu.getByRole("spinbutton", { name: "East–west" });
    await expect(ew).toHaveAttribute("aria-valuenow", "60");
    // the west side (clear of the menu, which opens east of the spot) dragged west: the box grows east-west
    await dragBy(page, page.locator(".ka-grip-w"), -40, 0);
    const after = Number(await ew.getAttribute("aria-valuenow"));
    expect(after).toBeGreaterThan(60);
    // a chip change moves the map's handles (the box glides there): End makes it 4000 m east-west
    const before = (await page.locator(".ka-grip-w").boundingBox())!;
    await ew.focus();
    await page.keyboard.press("End");
    await expect.poll(async () => (await page.locator(".ka-grip-w").boundingBox())!.x).toBeLessThan(before.x - 50);
    await menu.getByRole("spinbutton", { name: "North–south" }).focus();
    await page.keyboard.press("PageUp");
    await page.keyboard.press("PageUp");
    await menu.getByPlaceholder("Zone name").fill("Gate");
    await menu.getByTestId("zone-kind-pvp").click();
    await menu.getByRole("button", { name: "Add zone" }).click();
    await expect.poll(() => sent(kap.frames, "zones_add")[0]).toMatchObject({ name: "Gate", shape: "box", size: { x: 4000, y: 60, z: 80 }, pvp: "arena" });
    // (the drag moved only the west side: the east side stayed, so the centre moved west by half the growth)
    expect("radius" in sent(kap.frames, "zones_add")[0]).toBe(false);
    await expect(page.locator(".ka-zone.ka-zone-pvp span", { hasText: "Gate" })).toBeVisible();
    await expect(page.locator(".ka-box-grip")).toHaveCount(0);
  });

  test("a box zone's menu changes its size, not its radius", async ({ page }) => {
    const kap = await kilnwarden(page, "map", wall);
    await expect(page.locator(".ka-zone span", { hasText: "Long wall" })).toBeVisible(LOAD);
    await page.locator(".ka-zone span", { hasText: "Long wall" }).click();
    const menu = page.locator(".ka-map-menu");
    await expect(menu).toContainText("120 × 20 m, 30 m high");
    await expect(menu.getByRole("menuitem", { name: "Change the radius…" })).toHaveCount(0);
    await menu.getByRole("menuitem", { name: "Change the size…" }).click();
    await expect(page.locator(".ka-box-grip")).toHaveCount(9);
    await menu.getByTestId("zone-height-tower").click();
    await menu.getByRole("button", { name: "Save" }).click();
    await expect.poll(() => sent(kap.frames, "zones_add").at(-1)).toEqual({ name: "Long wall", x: 3000, y: 50, z: 2000, shape: "box", size: { x: 120, y: 100, z: 20 } });
    await expect(page.getByText("Long wall: 120 × 20 m, 100 m high")).toBeVisible();
  });
});

test.describe("the Kiln Launcher", () => {
  test("keeps a box a box: its sides in the table and the form, no radius to change on the map, saved without a radius", async ({ page }) => {
    const kap = await kapServer(page, wall);
    await page.goto(HARNESS("zones"));
    const row = page.getByRole("row", { name: /Long wall/ });
    await expect(row).toContainText("120 × 20 × 30 m", LOAD);
    await row.click();
    const form = page.locator("form", { has: page.getByText("Change Long wall", { exact: true }) });
    await expect(form.getByTestId("zone-kept-box")).toContainText("A box, 120 × 20 m, 30 m high. Saving keeps its shape and size.");
    await expect(form.getByRole("radiogroup", { name: "Shape" })).toHaveCount(0);
    await expect(form.getByRole("slider", { name: "Radius in metres, 1 to 2000" })).toHaveCount(0);
    await form.getByRole("button", { name: "Save zone" }).click();
    await page.getByRole("dialog").getByRole("button", { name: "Add anyway" }).click();
    await expect(page.getByText("Saved Long wall")).toBeVisible();
    const args = sent(kap.frames, "zones_add").at(-1)!;
    expect(Object.keys(args).sort()).toEqual(["allowAdmins", "deny", "name", "owners", "x", "y", "z"]);

    await page.goto(HARNESS("map"));
    await expect(page.locator(".ka-zone span", { hasText: "Long wall" })).toBeVisible(LOAD);
    await page.locator(".ka-zone span", { hasText: "Long wall" }).click();
    const menu = page.locator(".ka-map-menu");
    await expect(menu).toContainText("120 × 20 m, 30 m high · refuses Build");
    await expect(menu.getByRole("menuitem", { name: "Change the radius…" })).toHaveCount(0);
    await expect(menu.getByRole("menuitem", { name: "Change the size…" })).toHaveCount(0);
  });
});
